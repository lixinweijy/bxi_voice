cmake_minimum_required(VERSION 3.5)
project(webrtc_common_audio LANGUAGES CXX C)

include(../predefined.cmake)

include_directories(./ ../
)

set(COMMON_AUDIO_SOURCE_LIST
    ./audio_util.cc
    ./channel_buffer.cc
    ./resampler/push_resampler.cc
    ./resampler/push_sinc_resampler.cc
    ./resampler/sinc_resampler.cc
    ./third_party/ooura/fft_size_128/ooura_fft.cc
    # ./third_party/ooura/fft_size_128/ooura_fft_mips.cc
    ./third_party/ooura/fft_size_256/fft4g.cc
    ./signal_processing/dot_product_with_scale.cc
    ./signal_processing/splitting_filter.c
)

if(WEBRTC_TARGET_X86)
    list(APPEND COMMON_AUDIO_SOURCE_LIST
        ./resampler/sinc_resampler_avx2.cc
        ./resampler/sinc_resampler_sse.cc
        ./third_party/ooura/fft_size_128/ooura_fft_sse2.cc)
    set_source_files_properties(./resampler/sinc_resampler_avx2.cc
        PROPERTIES COMPILE_OPTIONS "-mavx2;-mfma")
elseif(WEBRTC_TARGET_HAS_NEON)
    list(APPEND COMMON_AUDIO_SOURCE_LIST
        ./resampler/sinc_resampler_neon.cc
        ./third_party/ooura/fft_size_128/ooura_fft_neon.cc)
endif()

add_library(webrtc_common_audio STATIC ${COMMON_AUDIO_SOURCE_LIST})
