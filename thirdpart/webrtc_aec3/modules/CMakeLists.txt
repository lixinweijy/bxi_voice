cmake_minimum_required(VERSION 3.16)

file(GLOB AEC3_SOURCES CONFIGURE_DEPENDS audio_processing/aec3/*.cc)
file(GLOB AGC2_SOURCES CONFIGURE_DEPENDS
    audio_processing/agc2/*.cc
    audio_processing/agc2/rnn_vad/*.cc)
file(GLOB NS_SOURCES CONFIGURE_DEPENDS audio_processing/ns/*.cc)

list(FILTER AEC3_SOURCES EXCLUDE REGEX "(_unittest|mock_|_test\\.|neural_residual_echo_estimator|_avx2\\.cc$)")
list(FILTER AGC2_SOURCES EXCLUDE REGEX "(_unittest|testing_|test_utils|_test\\.|_tool\\.|_avx2\\.cc$)")
list(FILTER NS_SOURCES EXCLUDE REGEX "_unittest")

set(AUDIO_PROCESSING_SOURCE_LIST
    audio_processing/audio_buffer.cc
    audio_processing/capture_mixer/capture_mixer.cc
    audio_processing/capture_mixer/audio_content_analyzer.cc
    audio_processing/capture_mixer/channel_content_remixer.cc
    audio_processing/capture_mixer/dc_levels_estimator.cc
    audio_processing/capture_mixer/energy_estimator.cc
    audio_processing/capture_mixer/remixing_logic.cc
    audio_processing/capture_mixer/saturation_estimator.cc
    audio_processing/gain_controller2.cc
    audio_processing/high_pass_filter.cc
    audio_processing/include/aec_dump.cc
    audio_processing/logging/apm_data_dumper.cc
    audio_processing/splitting_filter.cc
    audio_processing/three_band_filter_bank.cc
    audio_processing/utility/cascaded_biquad_filter.cc
    audio_processing/utility/pffft_wrapper.cc
    ${AEC3_SOURCES}
    ${AGC2_SOURCES}
    ${NS_SOURCES}
)

set(_webrtc_x86_sources
    audio_processing/aec3/adaptive_fir_filter_avx2.cc
    audio_processing/aec3/adaptive_fir_filter_erl_avx2.cc
    audio_processing/aec3/fft_data_avx2.cc
    audio_processing/aec3/matched_filter_avx2.cc
    audio_processing/aec3/vector_math_avx2.cc
    audio_processing/agc2/rnn_vad/vector_math_avx2.cc)

if(WEBRTC_TARGET_X86)
    list(APPEND AUDIO_PROCESSING_SOURCE_LIST ${_webrtc_x86_sources})
    set_source_files_properties(${_webrtc_x86_sources}
        PROPERTIES COMPILE_OPTIONS "-mavx2;-mfma")
endif()

add_library(webrtc_audio_processing STATIC ${AUDIO_PROCESSING_SOURCE_LIST})
