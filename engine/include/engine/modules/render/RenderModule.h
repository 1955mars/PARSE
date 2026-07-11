#pragma once
#include <array>
#include <string>
#include <Eigen/Core>
#include "engine/module/IModule.h"
#include "engine/types/SceneGraph.h"
#include "engine/types/Camera.h"

namespace engine {

struct RenderRequest { SceneGraph scene; Camera camera; std::string out_png; };

// CPU mesh-path renderer (SPIKE-2: no GL context — see docs/spikes/SPIKE-2-headless-gl.md).
// Projects each SceneObject's triangles through the camera, z-buffers, two-sided Lambert-shades,
// and writes an 8-bit RGB PNG. Deterministic: fixed light + per-object palette + integer raster.
class RenderModule : public IModule<RenderRequest, std::string> {  // returns out path
public:
    struct Config {
        int   width = 0, height = 0;                 // 0 = take from camera intrinsics
        std::array<std::uint8_t, 3> background{30, 30, 36};
        Eigen::Vector3f light_dir{-0.4f, -1.0f, -0.6f};  // world-space, toward the surfaces
        float ambient = 0.25f;                       // [0,1] fill so unlit faces stay visible
    };
    RenderModule() = default;
    explicit RenderModule(Config cfg) : cfg_(cfg) {}
    std::string name() const override { return "render"; }
    Result<std::string> run(const RenderRequest& in, const Context& ctx) override;

private:
    Config cfg_;
};

}  // namespace engine
