#include "engine/modules/mesh/MarchingTetrahedra.h"

#include <array>
#include <cstdint>
#include <unordered_map>
#include <utility>

#include <Eigen/Geometry>

namespace engine::mesh_geom {
namespace {

constexpr int kCornerOffset[8][3] = {
    {0, 0, 0}, {1, 0, 0}, {1, 1, 0}, {0, 1, 0},
    {0, 0, 1}, {1, 0, 1}, {1, 1, 1}, {0, 1, 1},
};

// Kuhn/Freudenthal split of a cell into 6 tets sharing diagonal 0->6 (crack-free across cells).
constexpr int kTetra[6][4] = {
    {0, 1, 2, 6}, {0, 1, 5, 6}, {0, 3, 2, 6},
    {0, 3, 7, 6}, {0, 4, 5, 6}, {0, 4, 7, 6},
};

inline std::uint64_t edge_key(std::uint32_t a, std::uint32_t b) {
    if (a > b) std::swap(a, b);
    return (std::uint64_t(a) << 32) | std::uint64_t(b);
}

}  // namespace

Mesh marching_tetrahedra(const ScalarField& field, float iso) {
    Mesh mesh;
    if (!field.valid()) return mesh;

    const int nx = field.dims.x(), ny = field.dims.y(), nz = field.dims.z();

    std::unordered_map<std::uint64_t, std::uint32_t> edge_vert;

    // Interpolated vertex on the edge between global corners ga,gb, welded by edge key and
    // ordered by global index so the result is independent of traversal order (determinism).
    auto vertex_on_edge = [&](std::uint32_t ga, const Eigen::Vector3f& pa, float va,
                              std::uint32_t gb, const Eigen::Vector3f& pb, float vb) -> std::uint32_t {
        const std::uint64_t key = edge_key(ga, gb);
        auto it = edge_vert.find(key);
        if (it != edge_vert.end()) return it->second;
        std::uint32_t lo = ga, hi = gb;
        Eigen::Vector3f plo = pa, phi = pb;
        float vlo = va, vhi = vb;
        if (lo > hi) { std::swap(lo, hi); std::swap(plo, phi); std::swap(vlo, vhi); }
        const float denom = vhi - vlo;
        const float t = (denom != 0.0f) ? (iso - vlo) / denom : 0.5f;
        const auto idx = std::uint32_t(mesh.verts.size());
        mesh.verts.push_back(plo + t * (phi - plo));
        edge_vert.emplace(key, idx);
        return idx;
    };

    auto add_triangle = [&](std::uint32_t i0, std::uint32_t i1, std::uint32_t i2,
                            const Eigen::Vector3f& inside_ref) {
        const Eigen::Vector3f& p0 = mesh.verts[i0];
        const Eigen::Vector3f& p1 = mesh.verts[i1];
        const Eigen::Vector3f& p2 = mesh.verts[i2];
        const Eigen::Vector3f n = (p1 - p0).cross(p2 - p0);
        if (n.dot(p0 - inside_ref) < 0.0f)
            mesh.tris.emplace_back(int(i0), int(i2), int(i1));  // outward normal
        else
            mesh.tris.emplace_back(int(i0), int(i1), int(i2));
    };

    auto global_index = [&](int x, int y, int z) { return std::uint32_t(field.index(x, y, z)); };

    for (int z = 0; z + 1 < nz; ++z)
        for (int y = 0; y + 1 < ny; ++y)
            for (int x = 0; x + 1 < nx; ++x) {
                std::uint32_t cg[8];
                Eigen::Vector3f cp[8];
                float cv[8];
                for (int c = 0; c < 8; ++c) {
                    const int cx = x + kCornerOffset[c][0];
                    const int cy = y + kCornerOffset[c][1];
                    const int cz = z + kCornerOffset[c][2];
                    cg[c] = global_index(cx, cy, cz);
                    cp[c] = field.pos(cx, cy, cz);
                    cv[c] = field.at(cx, cy, cz);
                }

                for (const auto& tet : kTetra) {
                    int in[4], out[4], nin = 0, nout = 0;  // inside == value < iso
                    Eigen::Vector3f inside_centroid = Eigen::Vector3f::Zero();
                    for (int k = 0; k < 4; ++k) {
                        const int c = tet[k];
                        if (cv[c] < iso) { in[nin++] = c; inside_centroid += cp[c]; }
                        else { out[nout++] = c; }
                    }
                    if (nin == 0 || nin == 4) continue;
                    inside_centroid /= float(nin);

                    auto edge_v = [&](int ca, int cb) {
                        return vertex_on_edge(cg[ca], cp[ca], cv[ca], cg[cb], cp[cb], cv[cb]);
                    };

                    if (nin == 1) {
                        const int a = in[0];
                        add_triangle(edge_v(a, out[0]), edge_v(a, out[1]), edge_v(a, out[2]),
                                     inside_centroid);
                    } else if (nin == 3) {
                        const int a = out[0];
                        add_triangle(edge_v(a, in[0]), edge_v(a, in[1]), edge_v(a, in[2]),
                                     inside_centroid);
                    } else {  // nin == 2: quad crossing -> two triangles
                        const int a = in[0], b = in[1];
                        const std::uint32_t v_ac = edge_v(a, out[0]);
                        const std::uint32_t v_ad = edge_v(a, out[1]);
                        const std::uint32_t v_bc = edge_v(b, out[0]);
                        const std::uint32_t v_bd = edge_v(b, out[1]);
                        add_triangle(v_ac, v_ad, v_bd, inside_centroid);
                        add_triangle(v_ac, v_bd, v_bc, inside_centroid);
                    }
                }
            }

    if (!mesh.verts.empty()) {
        Eigen::Vector3f c = Eigen::Vector3f::Zero();
        for (const auto& v : mesh.verts) c += v;
        mesh.centroid = c / float(mesh.verts.size());
    }
    return mesh;
}

}  // namespace engine::mesh_geom
