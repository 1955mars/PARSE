#include "engine/modules/render/RenderModule.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <limits>
#include <vector>

namespace engine {
namespace {

// --- self-contained PNG (8-bit RGB): stored DEFLATE blocks, no zlib/libpng ---

std::uint32_t crc32(const std::uint8_t* p, std::size_t n) {
    static std::uint32_t table[256];
    static bool init = [] {
        for (std::uint32_t i = 0; i < 256; ++i) {
            std::uint32_t c = i;
            for (int k = 0; k < 8; ++k) c = (c & 1) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
            table[i] = c;
        }
        return true;
    }();
    (void)init;
    std::uint32_t c = 0xFFFFFFFFu;
    for (std::size_t i = 0; i < n; ++i) c = table[(c ^ p[i]) & 0xFF] ^ (c >> 8);
    return c ^ 0xFFFFFFFFu;
}

void put_be32(std::vector<std::uint8_t>& v, std::uint32_t x) {
    v.push_back(x >> 24); v.push_back(x >> 16); v.push_back(x >> 8); v.push_back(x);
}

void chunk(std::ofstream& os, const char type[4], const std::vector<std::uint8_t>& data) {
    std::uint8_t len[4] = {std::uint8_t(data.size() >> 24), std::uint8_t(data.size() >> 16),
                           std::uint8_t(data.size() >> 8), std::uint8_t(data.size())};
    os.write(reinterpret_cast<char*>(len), 4);
    std::vector<std::uint8_t> tc(type, type + 4);
    tc.insert(tc.end(), data.begin(), data.end());
    os.write(reinterpret_cast<const char*>(&tc[0]), 4);
    if (!data.empty()) os.write(reinterpret_cast<const char*>(data.data()), data.size());
    std::vector<std::uint8_t> be; put_be32(be, crc32(tc.data(), tc.size()));
    os.write(reinterpret_cast<char*>(be.data()), 4);
}

bool write_png(const std::string& path, int w, int h, const std::vector<std::uint8_t>& rgb) {
    std::ofstream os(path, std::ios::binary);
    if (!os) return false;
    const std::uint8_t sig[8] = {137, 80, 78, 71, 13, 10, 26, 10};
    os.write(reinterpret_cast<const char*>(sig), 8);

    std::vector<std::uint8_t> ihdr;
    put_be32(ihdr, std::uint32_t(w)); put_be32(ihdr, std::uint32_t(h));
    ihdr.insert(ihdr.end(), {8, 2, 0, 0, 0});  // 8-bit, RGB, deflate, no filter, no interlace
    chunk(os, "IHDR", ihdr);

    std::vector<std::uint8_t> raw;                 // filter byte 0 per scanline + RGB
    raw.reserve(std::size_t(h) * (1 + 3 * w));
    for (int y = 0; y < h; ++y) {
        raw.push_back(0);
        const std::uint8_t* row = &rgb[std::size_t(y) * 3 * w];
        raw.insert(raw.end(), row, row + 3 * w);
    }

    std::vector<std::uint8_t> z = {0x78, 0x01};    // zlib header
    std::size_t off = 0;
    while (off < raw.size() || raw.empty()) {
        std::size_t n = std::min<std::size_t>(65535, raw.size() - off);
        bool last = off + n >= raw.size();
        z.push_back(last ? 1 : 0);
        z.push_back(n & 0xFF); z.push_back((n >> 8) & 0xFF);
        std::uint16_t nl = ~std::uint16_t(n);
        z.push_back(nl & 0xFF); z.push_back((nl >> 8) & 0xFF);
        z.insert(z.end(), raw.begin() + off, raw.begin() + off + n);
        off += n;
        if (last) break;
    }
    std::uint32_t a = 1, b = 0;                     // Adler-32
    for (std::uint8_t x : raw) { a = (a + x) % 65521; b = (b + a) % 65521; }
    put_be32(z, (b << 16) | a);
    chunk(os, "IDAT", z);
    chunk(os, "IEND", {});
    return bool(os);
}

// --- deterministic per-object palette ---
std::array<std::uint8_t, 3> palette(std::int32_t id) {
    static const std::array<std::uint8_t, 3> p[] = {
        {200, 90, 70}, {90, 160, 210}, {120, 200, 120}, {220, 190, 90},
        {180, 120, 200}, {90, 200, 200}, {210, 140, 90}, {160, 160, 170}};
    std::size_t i = std::size_t(std::uint32_t(id)) % (sizeof(p) / sizeof(p[0]));
    return p[i];
}

}  // namespace

Result<std::string> RenderModule::run(const RenderRequest& in, const Context& ctx) {
    using Err = Result<std::string>;
    const int W = cfg_.width  > 0 ? cfg_.width  : in.camera.K.width;
    const int H = cfg_.height > 0 ? cfg_.height : in.camera.K.height;
    if (W <= 0 || H <= 0) return Err::err("render", "invalid image size (camera intrinsics unset?)");
    if (in.out_png.empty()) return Err::err("render", "out_png path is empty");

    const auto& K = in.camera.K;
    const Eigen::Matrix3f& R = in.camera.pose.R;
    const Eigen::Vector3f& t = in.camera.pose.t;
    const Eigen::Vector3f L = (-cfg_.light_dir).normalized();
    constexpr float kNear = 1e-4f;

    std::vector<std::uint8_t> rgb(std::size_t(W) * H * 3);
    for (std::size_t i = 0; i < std::size_t(W) * H; ++i) {
        rgb[3 * i] = cfg_.background[0]; rgb[3 * i + 1] = cfg_.background[1];
        rgb[3 * i + 2] = cfg_.background[2];
    }
    std::vector<float> depth(std::size_t(W) * H, std::numeric_limits<float>::infinity());

    for (const auto& obj : in.scene.objects) {
        const auto base = palette(obj.id);
        for (const auto& tri : obj.mesh.tris) {
            Eigen::Vector3f wpt[3], cpt[3];
            Eigen::Vector2f s[3];
            bool ok = true;
            for (int k = 0; k < 3; ++k) {
                if (tri[k] < 0 || tri[k] >= int(obj.mesh.verts.size())) { ok = false; break; }
                wpt[k] = obj.transform * obj.mesh.verts[tri[k]];
                cpt[k] = R * wpt[k] + t;
                if (cpt[k].z() <= kNear) { ok = false; break; }  // behind / on camera: skip
                s[k] = {K.fx * cpt[k].x() / cpt[k].z() + K.cx,
                        K.fy * cpt[k].y() / cpt[k].z() + K.cy};
            }
            if (!ok) continue;

            Eigen::Vector3f n = (wpt[1] - wpt[0]).cross(wpt[2] - wpt[0]);
            float nn = n.norm();
            if (nn < 1e-20f) continue;
            float lambert = std::abs(n.dot(L) / nn);            // two-sided
            float shade = cfg_.ambient + (1.f - cfg_.ambient) * lambert;

            float area = (s[1].x() - s[0].x()) * (s[2].y() - s[0].y()) -
                         (s[2].x() - s[0].x()) * (s[1].y() - s[0].y());
            if (std::abs(area) < 1e-9f) continue;
            const float inv = 1.f / area;

            int minx = std::max(0, int(std::floor(std::min({s[0].x(), s[1].x(), s[2].x()}))));
            int maxx = std::min(W - 1, int(std::ceil(std::max({s[0].x(), s[1].x(), s[2].x()}))));
            int miny = std::max(0, int(std::floor(std::min({s[0].y(), s[1].y(), s[2].y()}))));
            int maxy = std::min(H - 1, int(std::ceil(std::max({s[0].y(), s[1].y(), s[2].y()}))));

            for (int y = miny; y <= maxy; ++y) {
                for (int x = minx; x <= maxx; ++x) {
                    float px = x + 0.5f, py = y + 0.5f;
                    float w0 = ((s[1].x() - px) * (s[2].y() - py) -
                                (s[2].x() - px) * (s[1].y() - py)) * inv;
                    float w1 = ((s[2].x() - px) * (s[0].y() - py) -
                                (s[0].x() - px) * (s[2].y() - py)) * inv;
                    float w2 = 1.f - w0 - w1;
                    if (w0 < 0 || w1 < 0 || w2 < 0) continue;
                    float z = w0 * cpt[0].z() + w1 * cpt[1].z() + w2 * cpt[2].z();
                    std::size_t idx = std::size_t(y) * W + x;
                    if (z >= depth[idx]) continue;
                    depth[idx] = z;
                    rgb[3 * idx]     = std::uint8_t(std::clamp(base[0] * shade, 0.f, 255.f));
                    rgb[3 * idx + 1] = std::uint8_t(std::clamp(base[1] * shade, 0.f, 255.f));
                    rgb[3 * idx + 2] = std::uint8_t(std::clamp(base[2] * shade, 0.f, 255.f));
                }
            }
        }
    }

    if (!write_png(in.out_png, W, H, rgb))
        return Err::err("render", "failed to write PNG: " + in.out_png);
    ctx.log("render: wrote " + in.out_png + " (" + std::to_string(W) + "x" +
            std::to_string(H) + ")");
    return Err::ok(in.out_png);
}

}  // namespace engine
