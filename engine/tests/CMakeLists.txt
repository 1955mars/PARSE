find_package(GTest CONFIG REQUIRED)
add_executable(engine_tests test_types.cpp)
target_link_libraries(engine_tests PRIVATE parse_engine GTest::gtest GTest::gtest_main)
include(GoogleTest)
gtest_discover_tests(engine_tests)

# M0-3 ingest golden test — runs against the committed data/sample fixture.
add_executable(ingest_tests test_ingest.cpp)
target_link_libraries(ingest_tests PRIVATE parse_engine GTest::gtest GTest::gtest_main)
target_compile_definitions(ingest_tests PRIVATE
    PARSE_SAMPLE_DIR="${CMAKE_SOURCE_DIR}/data/sample")
gtest_discover_tests(ingest_tests)

# M0-4 mesh geometry core (SPIKE-1 resolution): marching-tetrahedra isosurfacing.
add_executable(mesh_geometry_tests test_mesh_geometry.cpp)
target_link_libraries(mesh_geometry_tests PRIVATE parse_engine GTest::gtest GTest::gtest_main)
gtest_discover_tests(mesh_geometry_tests)

# M0-5 segmentation golden test — connected components on the data/sample fixture.
add_executable(segmentation_tests test_segmentation.cpp)
target_link_libraries(segmentation_tests PRIVATE parse_engine GTest::gtest GTest::gtest_main)
target_compile_definitions(segmentation_tests PRIVATE
    PARSE_SAMPLE_DIR="${CMAKE_SOURCE_DIR}/data/sample")
gtest_discover_tests(segmentation_tests)

# M0-6 mesh extraction — voxel occupancy + marching tetrahedra on the mug cluster.
add_executable(mesh_extraction_tests test_mesh_extraction.cpp)
target_link_libraries(mesh_extraction_tests PRIVATE parse_engine GTest::gtest GTest::gtest_main)
target_compile_definitions(mesh_extraction_tests PRIVATE
    PARSE_SAMPLE_DIR="${CMAKE_SOURCE_DIR}/data/sample")
gtest_discover_tests(mesh_extraction_tests)

# M0-7 physics — Bullet drop-to-rest: settle + no fall-through + determinism.
add_executable(physics_tests test_physics.cpp)
target_link_libraries(physics_tests PRIVATE parse_engine GTest::gtest GTest::gtest_main)
gtest_discover_tests(physics_tests)

# M0-8 render — CPU mesh rasterizer (SPIKE-2): valid non-empty PNG with foreground + determinism.
add_executable(render_tests test_render.cpp)
target_link_libraries(render_tests PRIVATE parse_engine GTest::gtest GTest::gtest_main)
target_compile_definitions(render_tests PRIVATE PARSE_TMP_DIR="${CMAKE_CURRENT_BINARY_DIR}")
gtest_discover_tests(render_tests)

# M0-9 orchestrator — end-to-end M0 slice through the pipeline on the data/sample fixture.
add_executable(orchestrator_tests test_orchestrator.cpp)
target_link_libraries(orchestrator_tests PRIVATE parse_engine GTest::gtest GTest::gtest_main)
target_compile_definitions(orchestrator_tests PRIVATE
    PARSE_SAMPLE_DIR="${CMAKE_SOURCE_DIR}/data/sample"
    PARSE_TMP_DIR="${CMAKE_CURRENT_BINARY_DIR}")
gtest_discover_tests(orchestrator_tests)

# M1-3 rearrange — prompt → heuristic placements → physics validation → scoring.
add_executable(rearrange_tests test_rearrange.cpp)
target_link_libraries(rearrange_tests PRIVATE parse_engine GTest::gtest GTest::gtest_main)
gtest_discover_tests(rearrange_tests)

# M1-2 material — VLM classifier behind an interface (heuristic default, mock in tests).
add_executable(material_tests test_material.cpp)
target_link_libraries(material_tests PRIVATE parse_engine GTest::gtest GTest::gtest_main)
gtest_discover_tests(material_tests)
