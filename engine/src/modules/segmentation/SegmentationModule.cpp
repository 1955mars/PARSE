#include "engine/modules/segmentation/SegmentationModule.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <numeric>
#include <unordered_map>
#include <vector>

namespace engine {
namespace {

constexpr float kSH_C0 = 0.28209479177387814f;  // SH degree-0 basis (3DGS color convention)

Eigen::Vector3f base_color(const Gaussian& g) {
    return {0.5f + kSH_C0 * g.sh[0], 0.5f + kSH_C0 * g.sh[1], 0.5f + kSH_C0 * g.sh[2]};
}

// Union-find with path halving + union by size.
struct DisjointSet {
    std::vector<std::uint32_t> parent, size;
    explicit DisjointSet(std::size_t n) : parent(n), size(n, 1) {
        std::iota(parent.begin(), parent.end(), 0u);
    }
    std::uint32_t find(std::uint32_t x) {
        while (parent[x] != x) x = parent[x] = parent[parent[x]];
        return x;
    }
    void unite(std::uint32_t a, std::uint32_t b) {
        a = find(a); b = find(b);
        if (a == b) return;
        if (size[a] < size[b]) std::swap(a, b);
        parent[b] = a;
        size[a] += size[b];
    }
};

// Uniform-grid spatial index keyed by integer cell coords (cell size = link radius),
// so each splat only tests candidates in its 27 neighbouring cells.
struct CellKey {
    std::int32_t x, y, z;
    bool operator==(const CellKey& o) const { return x == o.x && y == o.y && z == o.z; }
};
struct CellHash {
    std::size_t operator()(const CellKey& c) const {
        std::size_t h = static_cast<std::uint32_t>(c.x) * 73856093u;
        h ^= static_cast<std::uint32_t>(c.y) * 19349663u;
        h ^= static_cast<std::uint32_t>(c.z) * 83492791u;
        return h;
    }
};

}  // namespace

Result<ObjectSet> SegmentationModule::run(const GaussianCloud& in, const Context& ctx) {
    const auto& splats = in.splats;
    const std::uint32_t n = static_cast<std::uint32_t>(splats.size());
    if (n == 0) return Result<ObjectSet>::err("segmentation", "empty gaussian cloud", 1);

    const float cell = cfg_.link_radius_m;
    const float r2 = cfg_.link_radius_m * cfg_.link_radius_m;
    const float c2 = cfg_.color_dist * cfg_.color_dist;
    auto cell_of = [&](const Eigen::Vector3f& p) {
        return CellKey{static_cast<std::int32_t>(std::floor(p.x() / cell)),
                       static_cast<std::int32_t>(std::floor(p.y() / cell)),
                       static_cast<std::int32_t>(std::floor(p.z() / cell))};
    };

    std::unordered_map<CellKey, std::vector<std::uint32_t>, CellHash> grid;
    grid.reserve(n);
    std::vector<Eigen::Vector3f> color(n);
    for (std::uint32_t i = 0; i < n; ++i) {
        grid[cell_of(splats[i].mean)].push_back(i);
        color[i] = base_color(splats[i]);
    }

    DisjointSet ds(n);
    for (std::uint32_t i = 0; i < n; ++i) {
        const CellKey base = cell_of(splats[i].mean);
        for (std::int32_t dx = -1; dx <= 1; ++dx)
            for (std::int32_t dy = -1; dy <= 1; ++dy)
                for (std::int32_t dz = -1; dz <= 1; ++dz) {
                    auto it = grid.find({base.x + dx, base.y + dy, base.z + dz});
                    if (it == grid.end()) continue;
                    for (std::uint32_t j : it->second) {
                        if (j <= i) continue;
                        if ((splats[i].mean - splats[j].mean).squaredNorm() > r2) continue;
                        if ((color[i] - color[j]).squaredNorm() > c2) continue;
                        ds.unite(i, j);
                    }
                }
    }

    // Gather members per component in ascending splat order (deterministic).
    std::unordered_map<std::uint32_t, std::vector<std::uint32_t>> members;
    for (std::uint32_t i = 0; i < n; ++i) members[ds.find(i)].push_back(i);

    std::vector<std::vector<std::uint32_t>> clusters;
    for (auto& [root, idx] : members)
        if (idx.size() >= cfg_.min_cluster_splats) clusters.push_back(std::move(idx));

    if (clusters.empty()) return Result<ObjectSet>::err("segmentation", "no clusters above min size", 2);

    // Largest first; tie-break on smallest member index for stable ids.
    std::sort(clusters.begin(), clusters.end(), [](const auto& a, const auto& b) {
        if (a.size() != b.size()) return a.size() > b.size();
        return a.front() < b.front();
    });

    // Largest cluster is the support surface / background (reserved id 0); rest get 1..k.
    ObjectSet out;
    out.objects.reserve(clusters.size());
    for (std::size_t c = 0; c < clusters.size(); ++c) {
        ObjectCluster oc;
        oc.id = (c == 0) ? ObjectSet::kBackgroundId : static_cast<std::int32_t>(c);
        oc.bounds.setEmpty();
        for (std::uint32_t idx : clusters[c]) oc.bounds.extend(splats[idx].mean);
        oc.splat_indices = std::move(clusters[c]);
        out.objects.push_back(std::move(oc));
    }

    ctx.log("segmentation: " + std::to_string(out.objects.size()) + " clusters from " +
            std::to_string(n) + " splats");
    return Result<ObjectSet>::ok(std::move(out));
}

}  // namespace engine
