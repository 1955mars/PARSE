#pragma once
#include <string>

namespace engine {

struct MaterialProps {
    float density_kg_m3 = 1000.0f;
    float friction = 0.5f;
    float restitution = 0.1f;
    bool is_static = false;
    std::string material_name = "unknown";
    float confidence = 0.0f;        // from the (later) LLM inference step
};

}  // namespace engine
