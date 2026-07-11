#include "engine/modules/material/MaterialClassifier.h"

#include <array>
#include <cstdlib>
#include <limits>

namespace engine {

namespace {

// SI presets — the single source of "sensible" physical props per material.
struct Preset { const char* name; float density; float friction; float restitution; };
constexpr std::array<Preset, 6> kPresets{{
    {"wood",    700.0f, 0.50f, 0.05f},
    {"ceramic", 2300.0f, 0.60f, 0.05f},
    {"plastic", 950.0f, 0.40f, 0.30f},
    {"metal",   7800.0f, 0.42f, 0.20f},
    {"glass",   2500.0f, 0.35f, 0.10f},
    {"unknown", 1000.0f, 0.50f, 0.10f},
}};

// Locate the value token after "key": in a flat JSON object. Returns npos if absent.
std::size_t value_pos(const std::string& j, const std::string& key) {
    const std::size_t k = j.find("\"" + key + "\"");
    if (k == std::string::npos) return std::string::npos;
    std::size_t c = j.find(':', k);
    if (c == std::string::npos) return std::string::npos;
    ++c;
    while (c < j.size() && (j[c] == ' ' || j[c] == '\t' || j[c] == '\n' || j[c] == '\r')) ++c;
    return c;
}

bool find_string(const std::string& j, const std::string& key, std::string& out) {
    std::size_t p = value_pos(j, key);
    if (p == std::string::npos || p >= j.size() || j[p] != '"') return false;
    const std::size_t end = j.find('"', p + 1);
    if (end == std::string::npos) return false;
    out = j.substr(p + 1, end - p - 1);
    return true;
}

bool find_number(const std::string& j, const std::string& key, float& out) {
    std::size_t p = value_pos(j, key);
    if (p == std::string::npos) return false;
    const char* start = j.c_str() + p;
    char* endp = nullptr;
    const double v = std::strtod(start, &endp);
    if (endp == start) return false;
    out = static_cast<float>(v);
    return true;
}

bool find_bool(const std::string& j, const std::string& key, bool& out) {
    std::size_t p = value_pos(j, key);
    if (p == std::string::npos) return false;
    if (j.compare(p, 4, "true") == 0) { out = true; return true; }
    if (j.compare(p, 5, "false") == 0) { out = false; return true; }
    return false;
}

}  // namespace

MaterialProps material_preset(const std::string& name) {
    for (const auto& p : kPresets) {
        if (name == p.name) {
            MaterialProps m;
            m.density_kg_m3 = p.density;
            m.friction = p.friction;
            m.restitution = p.restitution;
            m.material_name = p.name;
            return m;
        }
    }
    return material_preset("unknown");
}

Result<MaterialProps> HeuristicMaterialClassifier::classify(const MaterialRequest& in,
                                                            const Context& ctx) const {
    const auto& verts = in.mesh.verts;
    if (verts.empty()) return Result<MaterialProps>::err("material", "empty mesh", 1);

    Eigen::Vector3f lo = verts.front(), hi = verts.front();
    for (const auto& v : verts) { lo = lo.cwiseMin(v); hi = hi.cwiseMax(v); }
    const Eigen::Vector3f ext = hi - lo;                 // AABB size (m), y is up
    const float footprint = std::max(ext.x(), ext.z());
    const float height = ext.y();

    MaterialProps m;
    if (footprint > 0.4f && height < 0.4f * footprint) {  // large + flat -> furniture
        m = material_preset("wood");
        m.is_static = true;
    } else if (footprint < 0.25f) {                       // small object -> tableware default
        m = material_preset("ceramic");
    } else {
        m = material_preset("plastic");
    }
    m.confidence = 0.4f;                                  // a geometry guess, not a real reading
    ctx.log("material: heuristic -> " + m.material_name);
    return Result<MaterialProps>::ok(m);
}

std::string VlmMaterialClassifier::build_prompt(const MaterialRequest& in) {
    Eigen::Vector3f ext = Eigen::Vector3f::Zero();
    if (!in.mesh.verts.empty()) {
        Eigen::Vector3f lo = in.mesh.verts.front(), hi = in.mesh.verts.front();
        for (const auto& v : in.mesh.verts) { lo = lo.cwiseMin(v); hi = hi.cwiseMax(v); }
        ext = hi - lo;
    }
    return "Identify the material of the object in the image. Its bounding-box size is "
           + std::to_string(ext.x()) + " x " + std::to_string(ext.y()) + " x "
           + std::to_string(ext.z()) + " metres. Reply with a JSON object: {\"material\","
           "\"density_kg_m3\",\"friction\",\"restitution\",\"is_static\",\"confidence\"}.";
}

Result<MaterialProps> VlmMaterialClassifier::parse_response(const std::string& json) {
    MaterialProps m;
    if (!find_string(json, "material", m.material_name)) {
        // fall back to a preset by density alone if the label is missing
        m.material_name = "unknown";
    } else {
        m = material_preset(m.material_name);            // seed physical defaults from the label
    }
    float d = 0.f;
    if (!find_number(json, "density_kg_m3", d) || d <= 0.f)
        return Result<MaterialProps>::err("material", "VLM reply missing density", 2);
    m.density_kg_m3 = d;
    float f = 0.f;   if (find_number(json, "friction", f)) m.friction = f;
    float r = 0.f;   if (find_number(json, "restitution", r)) m.restitution = r;
    bool s = false;  if (find_bool(json, "is_static", s)) m.is_static = s;
    float c = 0.f;   if (find_number(json, "confidence", c)) m.confidence = c;
    return Result<MaterialProps>::ok(m);
}

Result<MaterialProps> VlmMaterialClassifier::classify(const MaterialRequest& in,
                                                      const Context& ctx) const {
    if (!transport_) return fallback_.classify(in, ctx);
    auto reply = transport_(build_prompt(in), in.rendered_crop_path);
    if (!reply) {
        ctx.log("material: VLM transport failed (" + reply.error().message + ") -> heuristic");
        return fallback_.classify(in, ctx);
    }
    auto parsed = parse_response(reply.value());
    if (!parsed) {
        ctx.log("material: VLM reply unparseable (" + parsed.error().message + ") -> heuristic");
        return fallback_.classify(in, ctx);
    }
    ctx.log("material: VLM -> " + parsed.value().material_name);
    return parsed;
}

}  // namespace engine
