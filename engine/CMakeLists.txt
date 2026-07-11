# The engine library + CLI. Must build under the engine-core preset WITHOUT CUDA.
find_package(Eigen3 CONFIG REQUIRED)
find_package(Bullet CONFIG REQUIRED)   # physics (M0-7): rigid-body drop-to-rest

file(GLOB_RECURSE ENGINE_SOURCES CONFIGURE_DEPENDS src/modules/*.cpp src/pipeline/*.cpp)

add_library(parse_engine ${ENGINE_SOURCES})
target_include_directories(parse_engine PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_include_directories(parse_engine PRIVATE ${BULLET_INCLUDE_DIRS})
target_link_libraries(parse_engine PUBLIC Eigen3::Eigen)
target_link_libraries(parse_engine PRIVATE ${BULLET_LIBRARIES})
target_compile_features(parse_engine PUBLIC cxx_std_20)

# TODO: as lanes land, link their libs behind this target:
#   curl+nlohmann_json (material, M1). Keep CUDA behind if(PARSE_ENABLE_CUDA).
# Render (M0-8): SPIKE-2 resolved to a self-contained CPU rasterizer + PNG writer (Eigen-only,
#   no GL/glfw/glad, no zlib/libpng) so engine-core stays headless on every CI runner —
#   see docs/spikes/SPIKE-2-headless-gl.md.
# Mesh/segmentation geometry: SPIKE-1 (M0-4) resolved to a self-contained marching-tetrahedra
#   core (Eigen-only, no open3d/pcl/cgal) — see docs/spikes/SPIKE-1-geometry-stack.md.

add_executable(parse src/main.cpp)
target_link_libraries(parse PRIVATE parse_engine)

if(PARSE_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()
