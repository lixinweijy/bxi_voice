cmake_minimum_required(VERSION 3.16)

project(test_doubao)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

add_executable(test_doubao test_doubao.cpp)
target_link_libraries(test_doubao core_lib)
