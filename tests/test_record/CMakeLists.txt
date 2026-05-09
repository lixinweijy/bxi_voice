cmake_minimum_required(VERSION 3.16)

project(test_record)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

add_executable(test_record test_record.cpp)
target_link_libraries(test_record core_lib)
