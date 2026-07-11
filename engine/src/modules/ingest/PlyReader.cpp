#include "PlyReader.h"

#include <cmath>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <sstream>
#include <unordered_map>
#include <vector>

namespace engine::ingest {
namespace {

// A parsed PLY property: its name and byte size within a fixed-width binary record.
struct Property {
    std::string name;
    std::size_t size = 0;   // bytes
    bool is_float = false;  // float32 / float64 vs integer
    bool is_signed = false;
};

std::size_t type_size(const std::string& t, bool& is_float, bool& is_signed) {
    is_float = false;
    is_signed = false;
    if (t == "float" || t == "float32") { is_float = true; return 4; }
    if (t == "double" || t == "float64") { is_float = true; return 8; }
    if (t == "char" || t == "int8") { is_signed = true; return 1; }
    if (t == "uchar" || t == "uint8") { return 1; }
    if (t == "short" || t == "int16") { is_signed = true; return 2; }
    if (t == "ushort" || t == "uint16") { return 2; }
    if (t == "int" || t == "int32") { is_signed = true; return 4; }
    if (t == "uint" || t == "uint32") { return 4; }
    return 0;  // unknown
}

// Interpret `size` little-endian bytes at `p` as a float value, per the property's kind.
float read_le_as_float(const std::uint8_t* p, const Property& prop) {
    if (prop.is_float) {
        if (prop.size == 4) {
            std::uint32_t bits;
            std::memcpy(&bits, p, 4);
            float f;
            std::memcpy(&f, &bits, 4);
            return f;
        }
        double d;
        std::memcpy(&d, p, 8);
        return static_cast<float>(d);
    }
    // Integer property.
    std::uint64_t u = 0;
    for (std::size_t k = 0; k < prop.size; ++k) u |= std::uint64_t(p[k]) << (8 * k);
    if (prop.is_signed) {
        std::int64_t s = static_cast<std::int64_t>(u);
        const std::uint64_t sign_bit = std::uint64_t(1) << (8 * prop.size - 1);
        if (u & sign_bit) s -= (std::int64_t(1) << (8 * prop.size));  // sign-extend
        return static_cast<float>(s);
    }
    return static_cast<float>(u);
}

float sigmoid(float x) { return 1.0f / (1.0f + std::exp(-x)); }

}  // namespace

Result<GaussianCloud> read_gaussian_ply(const std::string& path) {
    using Err = Result<GaussianCloud>;
    std::ifstream f(path, std::ios::binary);
    if (!f) return Err::err("ingest", "cannot open PLY: " + path, 2);

    // --- Parse the ASCII header line by line up to "end_header". ---
    std::string line;
    auto getline_trim = [&](std::string& out) -> bool {
        if (!std::getline(f, out)) return false;
        if (!out.empty() && out.back() == '\r') out.pop_back();  // tolerate CRLF
        return true;
    };

    if (!getline_trim(line) || line != "ply")
        return Err::err("ingest", "not a PLY file (bad magic): " + path, 3);

    std::size_t vertex_count = 0;
    bool have_vertex = false;
    std::vector<Property> props;
    bool in_vertex_element = false;

    while (getline_trim(line)) {
        if (line == "end_header") break;
        std::istringstream ls(line);
        std::string tok;
        ls >> tok;
        if (tok == "format") {
            std::string fmt;
            ls >> fmt;
            if (fmt != "binary_little_endian")
                return Err::err("ingest", "unsupported PLY format (need binary_little_endian): " + fmt, 4);
        } else if (tok == "element") {
            std::string ename;
            std::size_t count = 0;
            ls >> ename >> count;
            in_vertex_element = (ename == "vertex");
            if (in_vertex_element) { vertex_count = count; have_vertex = true; }
        } else if (tok == "property" && in_vertex_element) {
            std::string type, name;
            ls >> type >> name;
            if (type == "list")
                return Err::err("ingest", "list properties unsupported in vertex element", 5);
            Property p;
            p.name = name;
            p.size = type_size(type, p.is_float, p.is_signed);
            if (p.size == 0)
                return Err::err("ingest", "unknown PLY property type: " + type, 6);
            props.push_back(p);
        }
        // Other header lines (comment, obj_info, non-vertex elements) are ignored for M0.
    }

    if (!have_vertex) return Err::err("ingest", "PLY has no vertex element", 7);

    // Map property name -> byte offset within a record; compute the record stride.
    std::unordered_map<std::string, std::size_t> offset;
    std::unordered_map<std::string, const Property*> by_name;
    std::size_t stride = 0;
    for (const auto& p : props) {
        offset[p.name] = stride;
        by_name[p.name] = &p;
        stride += p.size;
    }
    auto has = [&](const std::string& n) { return by_name.count(n) != 0; };
    for (const char* req : {"x", "y", "z"})
        if (!has(req)) return Err::err("ingest", std::string("PLY missing property '") + req + "'", 8);

    // --- Read the fixed-width binary vertex records. ---
    std::vector<std::uint8_t> blob(stride * vertex_count);
    if (vertex_count > 0 && !f.read(reinterpret_cast<char*>(blob.data()),
                                    static_cast<std::streamsize>(blob.size())))
        return Err::err("ingest", "PLY body truncated (expected " +
                                      std::to_string(vertex_count) + " vertices)", 9);

    auto field = [&](const std::uint8_t* rec, const char* name, float dflt) -> float {
        auto it = by_name.find(name);
        if (it == by_name.end()) return dflt;
        return read_le_as_float(rec + offset[name], *it->second);
    };

    GaussianCloud cloud;
    cloud.splats.resize(vertex_count);
    cloud.bounds.setEmpty();

    for (std::size_t i = 0; i < vertex_count; ++i) {
        const std::uint8_t* rec = blob.data() + i * stride;
        Gaussian& g = cloud.splats[i];

        g.mean = {field(rec, "x", 0.f), field(rec, "y", 0.f), field(rec, "z", 0.f)};
        cloud.bounds.extend(g.mean);

        // scale_* stored as log-scale -> linear.
        g.scale = {std::exp(field(rec, "scale_0", 0.f)),
                   std::exp(field(rec, "scale_1", 0.f)),
                   std::exp(field(rec, "scale_2", 0.f))};

        // rot_* is (w, x, y, z); normalize (identity if absent).
        Eigen::Quaternionf q(field(rec, "rot_0", 1.f), field(rec, "rot_1", 0.f),
                             field(rec, "rot_2", 0.f), field(rec, "rot_3", 0.f));
        if (q.norm() > 0.f) q.normalize();
        g.rot = q;

        // opacity stored as a logit -> post-sigmoid [0,1].
        g.opacity = has("opacity") ? sigmoid(field(rec, "opacity", 0.f)) : 1.0f;

        // SH: band 0 = f_dc_0..2, then f_rest_0..44 -> 48 coeffs (matches Gaussian::sh).
        g.sh.fill(0.f);
        for (int c = 0; c < 3; ++c)
            g.sh[c] = field(rec, ("f_dc_" + std::to_string(c)).c_str(), 0.f);
        for (int c = 0; c < 45; ++c)
            g.sh[3 + c] = field(rec, ("f_rest_" + std::to_string(c)).c_str(), 0.f);

        g.object_id = -1;
    }

    if (vertex_count == 0) cloud.bounds.setEmpty();
    return Result<GaussianCloud>::ok(std::move(cloud));
}

}  // namespace engine::ingest
