# SPIKE-9 — Multi-instance 3D segmentation of a Gaussian splat

**Goal (Phase B):** assign every Gaussian in a trained `scene.ply` an **instance id** — segment *all*
objects, not one — as the objects of the semantic SceneGraph. Permissive-only, Apple-Silicon/Metal,
no CUDA.

## The core problem
2D promptable segmenters (SAM) are excellent per view but give **per-view masks with no cross-view
identity** — "mask 3 in view A" and "mask 5 in view B" may be the same object or not. Lifting a single
mask to 3D by depth is solved (we already do it in `splat_segment.py::lift_mask_to_3d`). The open
problem is **multi-view association**: consolidating per-view masks into globally-consistent 3D
instances, and assigning each Gaussian to exactly one.

## SOTA survey (what the field does)

| Method | Idea | Trades |
|---|---|---|
| **Gaussian Grouping** (ECCV'24) | add a learnable *identity feature* per Gaussian; train against SAM masks made view-consistent by a **DEVA** video tracker | strong; needs **per-scene training** of the identity field |
| **SAGA** (Segment Any 3D Gaussians) | distill SAM features into per-Gaussian features; scale-gated affinity clustering | training; feature memory |
| **FlashSplat** (ECCV'24) | **training-free**: cast 2D→3D label assignment as a global **linear/integer program** over multi-view masks → provably-optimal per-Gaussian labels; very fast | needs all-view masks + a solver; labels only as consistent as the 2D masks |
| **OmniSeg3D / contrastive lifting** | hierarchical contrastive 3D features from 2D masks | training; hierarchy tuning |
| **SAM 2** (2024) | promptable **video** segmentation with a memory bank → propagates a mask across frames with stable identity | treat an orbit/sweep as a "video" → cross-view identity *for free*; heavier model |
| **Open-vocab** (LangSplat, OpenGaussian, LEGaussians) | distill CLIP features → language-queryable | for *semantic labels*, complementary to instance ids |

## Our choice — training-free multi-view lift-and-vote (FlashSplat family)

`render/collect N views → SAM masks per view → project every Gaussian into each view (depth-gated) →
associate masks across views into instances → majority-vote a per-Gaussian instance id`.

**Why:**
- **Training-free** — no per-scene identity field to optimize (Gaussian Grouping/SAGA cost minutes of
  GPU per scene). One forward pass of SAM per view + linear algebra. Fits the on-device, no-CUDA target.
- **Reuses what we have** — `splat_render.py` renders views *and depth* (`return_depth`), and
  `lift_mask_to_3d` already does depth-gated 2D→3D. The new piece is only cross-view association.
- **Permissive** — MobileSAM and SAM 2 are **Apache-2.0**; msplat Apache-2.0. No non-commercial weights.
- **Mask source is swappable** — start with MobileSAM's `SamAutomaticMaskGenerator` (already vendored);
  upgrade to **SAM 2** (better masks + its video memory *is* the association step) behind the same seam.

**Cross-view association (the crux).** Each Gaussian records the set of `(view, mask)` it lands in
(depth-gated, so occluded hits are rejected). Two masks in different views are the *same instance* if
their Gaussian sets overlap strongly (IoU over shared Gaussians). Build a mask graph, take connected
components above a threshold → instances; each Gaussian votes for the instance holding most of its hits.
This is a simple, robust stand-in for FlashSplat's LP that we can validate first, then swap for the LP
(optimality) or SAM-2 tracking (temporal identity) without changing the interface.

## Interface & downstream

- Output: a per-Gaussian `int32 instance_id` array (and a colored-by-instance render for inspection),
  written alongside the ply. This is the M0 `Segmentation` replacement — feeds `ObjectSet` in the engine
  (each instance → an `ObjectCluster`), and each instance crop feeds the **VLM** ([[m1-material-vlm]]) for
  a semantic label + affordances (the SceneGraph's `semantic_label`).
- **Semantic labels** (what each object *is*) come from the VLM per-instance, not this spike — this spike
  is instances (the "what pixels/gaussians belong together"), labels are a thin follow-up.

## Plan
1. `recon/tools/splat_instances.py` — the pipeline above, MobileSAM auto-masks + our association.
2. Validate on the garden splat: distinct instances for table, plants, house, pots (colored render).
3. Follow-ups: SAM 2 mask source; FlashSplat LP association; wire instances → engine `ObjectSet`;
   per-instance VLM labels.

Licenses: MobileSAM (Apache-2.0), SAM 2 (Apache-2.0), msplat (Apache-2.0), numpy/scipy/Pillow (BSD/MIT).
