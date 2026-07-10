#pragma once
#include <string>
#include <Eigen/Core>
#include <Eigen/Geometry>

namespace engine {

struct CameraIntrinsics { float fx, fy, cx, cy; int width, height; };
struct CameraPose { Eigen::Matrix3f R; Eigen::Vector3f t; };  // world -> camera
struct Camera { CameraIntrinsics K; CameraPose pose; std::string id; };

}  // namespace engine
