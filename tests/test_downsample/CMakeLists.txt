cmake_minimum_required(VERSION 3.16)

project(test_downsample)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

add_executable(test_downsample test_downsample.cpp)
target_include_directories(test_downsample PRIVATE "${CMAKE_SOURCE_DIR}/src")
target_link_libraries(test_downsample core_lib)
