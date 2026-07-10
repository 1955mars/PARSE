cmake_minimum_required(VERSION 3.24)
project(PARSE LANGUAGES CXX)

option(PARSE_ENABLE_CUDA "Build CUDA-dependent paths" OFF)
option(PARSE_BUILD_TESTS "Build tests" ON)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Dependencies are declared in third_party/vcpkg.json. Configure with:
#   cmake --preset engine-core -DCMAKE_TOOLCHAIN_FILE=<vcpkg>/scripts/buildsystems/vcpkg.cmake
# The engine-core profile must build WITHOUT CUDA.

add_subdirectory(engine)
