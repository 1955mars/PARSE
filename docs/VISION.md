# PARSE — Product Vision

*Objective-driven reorganization of real spaces.*

## North star

Point a phone at a real space. Give a **goal** — "organize for space," "for ease of use,"
"for style," "stage this empty room to sell," "make my desk more productive." PARSE reconstructs the
space, figures out **what should go where** (and what to *add*) to best satisfy that goal, keeps it
physically valid, and shows you believable options — including a **step-by-step plan** for how to get
there in real life.

The prompt is an **objective**, not a literal instruction. "Put the mug there" is the toy version.
"Organize this room for a toddler's safety" is the product.

## The one idea that makes it coherent: PARSE is a scene-graph transformer

```
reconstruct → SEMANTIC SCENE GRAPH
   → TRANSFORM under an objective:  re-pose existing  +  insert new (from catalog)  +  remove
   → PLAN:  start graph → goal graph → ordered, dependency-aware actions
   → validate physically → RENDER  (end-state  OR  step-by-step)
```

Everything collapses into two verbs on one spine:

- **Perceive = fill the graph** — what objects exist, what they *are*, what they're *for* (affordances),
  what supports/contains what, the room's structure and circulation.
- **Organize = transform the graph** — given an objective, decide new poses / assignments / additions,
  kept physically valid.

The **LLM/VLM is the reasoning core**, not a side feature: it interprets the objective, recognizes
objects and affordances, and proposes layouts. (The on-device material classifier already shipped is
the first brick of exactly this.)

## Use-case landscape

Every use case is the *same engine* with a different **objective function + constraints**. They cluster
into five families — four **computable** (feasible early, verifiable, trustworthy) and one **subjective**
(huge pull, VLM-judged, hardest to make consistent).

| Objective family | Nature | Example use cases |
|---|---|---|
| **Space & storage** | computable (packing / free-area) | small-space living (studio/dorm); closet/pantry/garage slotting; warehouse slotting + pick-path; "will my furniture fit the new place?" |
| **Flow & circulation** | computable (path/graph) | retail & shelf merchandising; restaurant/café seating; office/coworking planning; event & venue layout (capacity + egress) |
| **Ergonomics & ease-of-use** | computable (reach zones) | kitchen work-triangle; desk/workspace ergonomics; workshop tool layout |
| **Safety, accessibility & compliance** | rule-based (high trust) | aging-in-place / wheelchair accessibility; child/pet-proofing; fire egress compliance |
| **Aesthetics & style** | subjective (VLM-judged) | virtual staging (empty → furnished to sell); redecorate for a vibe/budget; "shop the look"; seasonal restyle |

### Transform modes (what the engine can do to a space)
1. **Reorganize** existing objects (from tidy — or from a **messy** starting state).
2. **Augment** — add *new* objects from a catalog to meet the objective (up to **empty → fully furnished**).
3. **Remove / declutter**.

### Output modes (how a result is delivered) — apply to *all* transforms
- **End-state** render (before → after).
- **Step-by-step plan** — the ordered, real-life actions to reach the goal.
- **A/B compare** options by objective score.
- **Restore-to-baseline** — recompute the plan to return a space to a saved "organized" state.
- **Fit-before-you-buy** — drop one product in and validate (fewer returns).

## Monetization

Two veins fall straight out of the vision:

- **Consumer + commerce.** Augmentation and staging recommend *real, buyable* products — the catalog
  is both a capability and the revenue engine ("here's the plan; here are the things to buy to do it").
- **B2B SaaS.** Real-estate virtual staging, retail merchandising, office/restaurant/venue planning,
  warehouse slotting. Accessibility/safety carries institutional and reimbursement angles.

## Strategy: beachhead vs. halo

- **Beachhead = computable objectives** on *existing* objects (declutter, small-space, accessibility).
  Feasible early, the objective is verifiable, and the result is trustworthy.
- **Halo = style / staging.** The strongest pull and the flagship demo, but it leans on the *subjective*
  objective and the *heaviest* catalog — so it's a "wow" target layered on top, not the first win.

## Capability roadmap

- **Phase 0 — Real-capture proof.** Run the current thin pipeline (reconstruct → segment one object →
  material → physics → rearrange → render) on a *real* capture. First honest read on real-room perception.
- **Phase A — The scene model (the spine).** Grow `SceneGraph` from {objects + transforms + materials}
  into a semantic/relational model: category, affordances, movable?, support/contains relations, room
  structure, capacity, constraints. Contracts-first; designed *informed by* Phase 0.
- **Phase B — Perception fills it.** Multi-instance segmentation (segment *everything*), VLM labels +
  affordances, detect surfaces/containers + room structure.
- **Phase C — The organizer transforms it.** Interpret objective → propose diverse layouts (LLM-planned)
  → physics/constraint-validate → score → rank. One objective family at a time. Adds **augmentation**
  (catalog query + place) alongside re-posing.
- **Phase Plan — Rearrangement planner.** start graph → goal graph → ordered, dependency-aware actions
  (clear-before-fill; buffer/staging for non-monotone cases). Powers step-by-step.
- **Phase D — Believable output + product surface.** Multi-object re-render (shadows/relighting, Tier-2
  multi-view heal), present N options, pick/refine.

## Known-hard problems (where "works in a demo" ≠ "works generally")

1. **Multi-instance 3D segmentation on clutter** — SAM-everything + 3D lift + stable identity across views.
2. **Objectives that match human judgment** — "space/flow/ergonomics/safety" are computable; **"style" is
   subjective** and leans on VLM judgment rather than a formula (consistency is the risk).
3. **Rearrangement planning** — the non-monotone case (needs a temporary **buffer**) is NP-hard in general;
   heuristics are fine at realistic object counts.
4. **Multi-object believable rendering** — the realism gap, multiplied across many moved/added objects.
5. **The catalog** — a library of physically-scaled, style-tagged 3D assets (retrieval vs. generative 3D).

---

*Current state (2026-07): the pipeline does prompt-driven **single-object** rearrangement on a
reconstructed scene, with on-device perception (segmentation, inpainting, material VLM) — a thin but
real slice of the spine above. Next: prove it on a real capture, then grow the scene model.*
