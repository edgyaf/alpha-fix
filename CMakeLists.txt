cmake_minimum_required(VERSION 3.19)
project(alpha-fix LANGUAGES C CXX VERSION 1.0.0)

# The SDK and network headers need C++17; older compilers (clang-10 in the
# Ubuntu 18.04 build image) default to C++14.
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_subdirectory(sdk)
add_subdirectory(network)

add_library(${PROJECT_NAME} SHARED main.cpp)

# Output alpha-fix.so / alpha-fix.dll, without the "lib" prefix on Linux.
set_target_properties(${PROJECT_NAME} PROPERTIES PREFIX "")

target_link_libraries(${PROJECT_NAME} PRIVATE
    OMP-SDK
    OMP-Network
)
