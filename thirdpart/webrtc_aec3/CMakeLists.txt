cmake_minimum_required(VERSION 3.16)
project(webrtc_aec3 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)
option(WEBRTC_ENABLE_ARMV7_NEON
       "Enable NEON on 32-bit ARM (the toolchain must provide NEON flags)"
       OFF)

string(TOLOWER "${CMAKE_SYSTEM_PROCESSOR}" WEBRTC_SYSTEM_PROCESSOR_LOWER)
set(WEBRTC_TARGET_X86 FALSE)
set(WEBRTC_TARGET_ARM64 FALSE)
set(WEBRTC_TARGET_ARM32 FALSE)
set(WEBRTC_TARGET_HAS_NEON FALSE)
if(WEBRTC_SYSTEM_PROCESSOR_LOWER MATCHES "^(x86_64|amd64|i[3-6]86)$")
    set(WEBRTC_TARGET_X86 TRUE)
elseif(WEBRTC_SYSTEM_PROCESSOR_LOWER MATCHES "^(aarch64|arm64)$")
    set(WEBRTC_TARGET_ARM64 TRUE)
    set(WEBRTC_TARGET_HAS_NEON TRUE)  # NEON/Advanced SIMD is mandatory in AArch64.
    add_compile_definitions(WEBRTC_ARCH_ARM64 WEBRTC_HAS_NEON)
elseif(WEBRTC_SYSTEM_PROCESSOR_LOWER MATCHES "^(arm|armv[5-8].*|armhf)$")
    set(WEBRTC_TARGET_ARM32 TRUE)
    add_compile_definitions(WEBRTC_ARCH_ARM WEBRTC_ARCH_ARM_V7)
    if(WEBRTC_ENABLE_ARMV7_NEON)
        set(WEBRTC_TARGET_HAS_NEON TRUE)
        add_compile_definitions(WEBRTC_HAS_NEON)
    endif()
endif()

add_compile_definitions(WEBRTC_APM_DEBUG_DUMP=0)
if(WIN32)
    add_compile_definitions(WEBRTC_WIN)
elseif(APPLE)
    add_compile_definitions(WEBRTC_MAC WEBRTC_POSIX)
elseif(UNIX)
    add_compile_definitions(WEBRTC_LINUX WEBRTC_POSIX)
endif()

include_directories(
    "${CMAKE_CURRENT_SOURCE_DIR}"
    "${CMAKE_CURRENT_SOURCE_DIR}/third_party/abseil-cpp"
)

file(GLOB_RECURSE WEBRTC_ABSL_SOURCES CONFIGURE_DEPENDS
    third_party/abseil-cpp/absl/*.cc)
add_library(webrtc_absl STATIC ${WEBRTC_ABSL_SOURCES})
target_include_directories(webrtc_absl PUBLIC third_party/abseil-cpp)

add_library(pffft STATIC third_party/pffft/src/pffft.c)
target_include_directories(pffft PUBLIC third_party/pffft/src)

add_library(rnnoise STATIC third_party/rnnoise/src/rnn_vad_weights.cc)
target_include_directories(rnnoise PUBLIC third_party/rnnoise/src)

add_subdirectory(api)
add_subdirectory(common_audio)
add_subdirectory(rtc_base)
add_subdirectory(system_wrappers)
add_subdirectory(modules)

add_library(webrtc_aec3 STATIC webrtc_aec3.cc)
target_include_directories(webrtc_aec3 PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(webrtc_aec3 PUBLIC
    webrtc_audio_processing
    webrtc_common_audio
    webrtc_api
    webrtc_base
    webrtc_sw
    pffft
    rnnoise
    webrtc_absl
)

option(WEBRTC_AEC3_BUILD_TESTS "Build the extracted WebRTC APM smoke test" OFF)
if(WEBRTC_AEC3_BUILD_TESTS)
    add_executable(webrtc_aec3_smoke_test smoke_test.cc)
    target_link_libraries(webrtc_aec3_smoke_test PRIVATE webrtc_aec3)
endif()
