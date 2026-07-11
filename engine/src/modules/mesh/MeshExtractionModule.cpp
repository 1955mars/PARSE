#include "engine/modules/mesh/MeshExtractionModule.h"

#include <cmath>
#include <limits>

#include <Eigen/Geometry>

#include "engine/modules/mesh/MarchingTetrahedra.h"

namespace engine {
namespace {

// Occupancy = union of per-splat ellipsoids. At a point p the field stores the smallest
// Mahalanobis distance to any splat; a corner is inside when that distance < iso_std.
// value(p) = min_g sqrt((p-m)^T Sigma_g^-1 (p-m)) - iso_std,  marched at iso 0.
constexpr float kInf = std::numeric_limits<float>::max();

}  // namespace

Result<Mesh> MeshExtractionModule::run(const MeshRequest& in, const Context& ctx) {
    if (in.cloud == nullptr) return Result<Mesh>::err("mesh", "null cloud", 1);
    if (in.cluster.splat_indices.empty()) return Result<Mesh>::err("mesh", "empty cluster", 2);
    if (!(in.voxel_size > 0.0f)) return Result<Mesh>::err("mesh", "voxel_size must be > 0", 3);

    const auto& splats = in.cloud->splats;
    const float spacing = in.voxel_size;
    const float iso = cfg_.iso_std;

    // Per-splat local frame (R^T) and inverse std-dev, plus the world-axis half-extent of its
    // iso_std ellipsoid. Splats below the opacity floor are dropped.
    struct Ellipsoid {
        Eigen::Vector3f mean, inv_scale, half_extent;
        Eigen::Matrix3f Rt;
    };
    std::vector<Ellipsoid> ells;
    ells.reserve(in.cluster.splat_indices.size());
    Eigen::AlignedBox3f box;  // AABB of the ellipsoids' surface extents
    for (std::uint32_t idx : in.cluster.splat_indices) {
        if (idx >= splats.size()) continue;
        const Gaussian& g = splats[idx];
        if (g.opacity < cfg_.opacity_floor) continue;
        Ellipsoid e;
        e.mean = g.mean;
        const Eigen::Vector3f s = g.scale.cwiseMax(1e-6f);
        e.inv_scale = s.cwiseInverse();
        e.Rt = g.rot.normalized().toRotationMatrix().transpose();
        // Half-extent along world axis j: iso*||row_j of (R*diag(s))|| = iso*sqrt(sum_i (R_ji s_i)^2).
        const Eigen::Matrix3f Rs = e.Rt.transpose() * s.asDiagonal();
        e.half_extent = iso * Rs.rowwise().norm();
        ells.push_back(e);
        box.extend(e.mean + e.half_extent);
        box.extend(e.mean - e.half_extent);
    }
    if (ells.empty()) return Result<Mesh>::err("mesh", "no splats above opacity floor", 4);

    // Pad by two voxels so a ring of guaranteed-outside corners encloses the surface (watertight).
    const Eigen::Vector3f pad = Eigen::Vector3f::Constant(2.0f * spacing);
    const Eigen::Vector3f lo = box.min() - pad;
    const Eigen::Vector3f hi = box.max() + pad;

    mesh_geom::ScalarField field;
    field.origin = lo;
    field.spacing = spacing;
    Eigen::Vector3i dims;
    for (int a = 0; a < 3; ++a)
        dims[a] = std::max(2, int(std::ceil((hi[a] - lo[a]) / spacing)) + 1);
    field.dims = dims;

    const long cells = long(dims.x()) * dims.y() * dims.z();
    if (cells > cfg_.max_cells)
        return Result<Mesh>::err("mesh", "grid too large; increase voxel_size", 5);

    // Scatter each ellipsoid into its index-space bbox, reducing by min Mahalanobis (order-independent).
    std::vector<float> min_maha2(std::size_t(cells), kInf);
    const float iso2 = iso * iso;
    for (const Ellipsoid& e : ells) {
        Eigen::Vector3i cmin, cmax;
        for (int a = 0; a < 3; ++a) {
            cmin[a] = std::max(0, int(std::floor((e.mean[a] - e.half_extent[a] - lo[a]) / spacing)));
            cmax[a] = std::min(dims[a] - 1,
                               int(std::ceil((e.mean[a] + e.half_extent[a] - lo[a]) / spacing)));
        }
        for (int z = cmin.z(); z <= cmax.z(); ++z)
            for (int y = cmin.y(); y <= cmax.y(); ++y)
                for (int x = cmin.x(); x <= cmax.x(); ++x) {
                    const Eigen::Vector3f p = field.pos(x, y, z);
                    const Eigen::Vector3f d = (e.Rt * (p - e.mean)).cwiseProduct(e.inv_scale);
                    const float m2 = d.squaredNorm();
                    if (m2 > iso2) continue;  // outside this ellipsoid; can't lower the min below iso
                    float& slot = min_maha2[std::size_t(field.index(x, y, z))];
                    if (m2 < slot) slot = m2;
                }
    }

    field.values.resize(std::size_t(cells));
    for (std::size_t i = 0; i < field.values.size(); ++i)
        field.values[i] = (min_maha2[i] == kInf) ? 1.0f : (std::sqrt(min_maha2[i]) - iso);

    Mesh mesh = mesh_geom::marching_tetrahedra(field, 0.0f);
    if (mesh.tris.empty())
        return Result<Mesh>::err("mesh", "empty isosurface (no occupied voxels)", 6);

    ctx.log("mesh: " + std::to_string(mesh.verts.size()) + " verts, " +
            std::to_string(mesh.tris.size()) + " tris from " + std::to_string(ells.size()) +
            " splats");
    return Result<Mesh>::ok(std::move(mesh));
}

}  // namespace engine
