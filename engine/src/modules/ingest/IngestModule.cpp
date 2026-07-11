#include "engine/modules/ingest/IngestModule.h"

#include <fstream>
#include <sstream>
#include <stdexcept>

#include "Json.h"
#include "PlyReader.h"

namespace engine {
namespace {

// Parse a SceneArtifact (cameras.json) into engine Cameras.
// Schema: contracts/schemas/scene_artifact.schema.json. pose.R is world->camera, row-major (9);
// pose.t is world->camera translation (3). Throws json/runtime errors on malformed input.
std::vector<Camera> parse_cameras(const std::string& text) {
    const ingest::json::Value root = ingest::json::parse(text);
    std::vector<Camera> cameras;
    if (!root.contains("cameras")) return cameras;  // schema allows an empty scene

    for (const auto& c : root.at("cameras").as_array()) {
        Camera cam;
        cam.id = c.at("id").as_string();

        const auto& k = c.at("intrinsics");
        cam.K.fx = static_cast<float>(k.at("fx").as_number());
        cam.K.fy = static_cast<float>(k.at("fy").as_number());
        cam.K.cx = static_cast<float>(k.at("cx").as_number());
        cam.K.cy = static_cast<float>(k.at("cy").as_number());
        cam.K.width = static_cast<int>(k.at("width").as_number());
        cam.K.height = static_cast<int>(k.at("height").as_number());

        const auto& pose = c.at("pose");
        const auto& R = pose.at("R").as_array();
        const auto& t = pose.at("t").as_array();
        if (R.size() != 9) throw std::runtime_error("cameras.json: pose.R must have 9 elements");
        if (t.size() != 3) throw std::runtime_error("cameras.json: pose.t must have 3 elements");
        for (int r = 0; r < 3; ++r)
            for (int col = 0; col < 3; ++col)
                cam.pose.R(r, col) = static_cast<float>(R[r * 3 + col].as_number());  // row-major
        for (int r = 0; r < 3; ++r)
            cam.pose.t(r) = static_cast<float>(t[r].as_number());

        cameras.push_back(std::move(cam));
    }
    return cameras;
}

std::string read_file(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    if (!f) throw std::runtime_error("cannot open " + path);
    std::ostringstream ss;
    ss << f.rdbuf();
    return ss.str();
}

}  // namespace

Result<IngestResult> IngestModule::run(const IngestRequest& in, const Context& ctx) {
    if (in.ply_path.empty())
        return Result<IngestResult>::err("ingest", "ply_path is empty", 1);

    auto cloud = ingest::read_gaussian_ply(in.ply_path);
    if (!cloud) return Result<IngestResult>::err(cloud.error());

    IngestResult result;
    result.cloud = std::move(cloud.value());

    if (!in.cameras_json_path.empty()) {
        try {
            result.cameras = parse_cameras(read_file(in.cameras_json_path));
        } catch (const std::exception& e) {
            return Result<IngestResult>::err("ingest",
                                             std::string("cameras.json: ") + e.what(), 10);
        }
    }

    ctx.log("ingest: loaded " + std::to_string(result.cloud.splats.size()) +
            " splats, " + std::to_string(result.cameras.size()) + " cameras");
    return Result<IngestResult>::ok(std::move(result));
}

}  // namespace engine
