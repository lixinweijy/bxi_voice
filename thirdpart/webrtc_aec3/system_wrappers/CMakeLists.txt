cmake_minimum_required(VERSION 3.16)

add_library(webrtc_sw STATIC
    source/clock.cc
    source/metrics.cc)
target_link_libraries(webrtc_sw PUBLIC webrtc_base)
