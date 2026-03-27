cmake_minimum_required(VERSION 3.5)
project(webrtc_3rdparty LANGUAGES CXX C)

include(../predefined.cmake)

include_directories(./ ../
)

set(PFFFT_SOURCE_LIST
    ./pffft/src/pffft.c
)
add_library(pffft STATIC ${PFFFT_SOURCE_LIST})

set(RNNOISE_SOURCE_LIST
    ./rnnoise/src/rnn_vad_weights.cc
)
add_library(rnnoise STATIC ${RNNOISE_SOURCE_LIST})
