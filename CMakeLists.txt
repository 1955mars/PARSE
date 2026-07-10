cmake_minimum_required(VERSION 3.24)
project(PARSE LANGUAGES CXX)

option(PARSE_ENABLE_CUDA "Build CUDA-dependent paths" OFF)
option(PARSE_BUILD_TESTS "Build tests" ON)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# ctest reads the test manifest from the build-tree root, so enable_testing()
# must run here (not only in engine/) or the root CTestTestfile.cmake is empty
# and `ctest` reports "No tests were found" even though the suites build.
if(PARSE_BUILD_TESTS)
    enable_testing()
endif()

# Dependencies are declared in third_party/vcpkg.json. Configure with:
#   cmake --preset engine-core -DCMAKE_TOOLCHAIN_FILE=<vcpkg>/scripts/buildsystems/vcpkg.cmake
# The engine-core profile must build WITHOUT CUDA.

add_subdirectory(engine)
