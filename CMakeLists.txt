cmake_minimum_required(VERSION 3.16)
project(bxi-voice)

# ================= 设置项 =================
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

# 默认把随源码带进来的第三方库编成静态库，减少安装包里的运行时依赖。
set(BUILD_SHARED_LIBS OFF CACHE BOOL "Build third-party libraries as static libraries" FORCE)
set(PA_BUILD_SHARED_LIBS OFF CACHE BOOL "Build PortAudio as a static library" FORCE)
set(PA_BUILD_TESTS OFF CACHE BOOL "Disable PortAudio tests" FORCE)
set(PA_BUILD_EXAMPLES OFF CACHE BOOL "Disable PortAudio examples" FORCE)
set(PA_USE_JACK OFF CACHE BOOL "Disable optional PortAudio JACK backend" FORCE)
set(PA_USE_PULSEAUDIO OFF CACHE BOOL "Disable optional PortAudio PulseAudio backend" FORCE)
set(PA_USE_SNDIO OFF CACHE BOOL "Disable optional PortAudio sndio backend" FORCE)
set(PA_USE_OSS OFF CACHE BOOL "Disable optional PortAudio OSS backend" FORCE)
set(BUILD_EXAMPLES OFF CACHE BOOL "Disable bundled third-party examples" FORCE)
set(WITH_GFLAGS OFF CACHE BOOL "Disable optional ng-log gflags dependency" FORCE)
set(WITH_GTEST OFF CACHE BOOL "Disable ng-log tests" FORCE)
set(WITH_GMOCK OFF CACHE BOOL "Disable ng-log mock tests" FORCE)
set(WITH_UNWIND none CACHE STRING "Disable optional ng-log unwind dependency" FORCE)
set(BUILD_TESTING OFF CACHE BOOL "Disable bundled third-party tests" FORCE)
set(ENABLE_PROGRAMS OFF CACHE BOOL "Disable mbedTLS programs" FORCE)
set(ENABLE_TESTING OFF CACHE BOOL "Disable mbedTLS tests" FORCE)
set(GEN_FILES OFF CACHE BOOL "Use checked-in mbedTLS generated files" FORCE)
set(MBEDTLS_FATAL_WARNINGS OFF CACHE BOOL "Do not treat mbedTLS warnings as errors" FORCE)
set(USE_TLS ON CACHE BOOL "Enable IXWebSocket TLS" FORCE)
set(USE_MBED_TLS ON CACHE BOOL "Use mbedTLS for IXWebSocket TLS" FORCE)
set(USE_OPEN_SSL OFF CACHE BOOL "Disable IXWebSocket OpenSSL backend" FORCE)
set(USE_ZLIB OFF CACHE BOOL "Disable IXWebSocket zlib dependency" FORCE)
set(IXWEBSOCKET_INSTALL OFF CACHE BOOL "Disable IXWebSocket install rules" FORCE)
set(BUILD_DEMO OFF CACHE BOOL "Disable IXWebSocket demos" FORCE)

# 核心：部署相关的 RPATH 设置。安装目录可整体移动，程序只从自身旁边的 lib 找库。
set(CMAKE_SKIP_BUILD_RPATH FALSE)
set(CMAKE_BUILD_WITH_INSTALL_RPATH FALSE)
set(CMAKE_INSTALL_RPATH_USE_LINK_PATH FALSE)
if(APPLE)
    set(AWSOME_EXE_INSTALL_RPATH "@loader_path/../lib")
    set(AWSOME_LIB_INSTALL_RPATH "@loader_path")
elseif(UNIX)
    set(AWSOME_EXE_INSTALL_RPATH "$ORIGIN/../lib")
    set(AWSOME_LIB_INSTALL_RPATH "$ORIGIN")
else()
    set(AWSOME_EXE_INSTALL_RPATH "")
    set(AWSOME_LIB_INSTALL_RPATH "")
endif()

add_definitions(-DRTC_DISABLE_LOGGING)

# ================= 导入第三方库 =================
find_package(OpenMP REQUIRED)
find_package(PkgConfig REQUIRED)
pkg_check_modules(SNDFILE REQUIRED sndfile)
pkg_check_modules(OPUS REQUIRED opus)

function(awsome_add_thirdparty_subdirectory source_dir)
    set(CMAKE_SKIP_INSTALL_RULES TRUE)
    add_subdirectory("${source_dir}" EXCLUDE_FROM_ALL)
endfunction()

# 添加子项目
awsome_add_thirdparty_subdirectory(thirdpart/webrtc_aec3)
awsome_add_thirdparty_subdirectory(thirdpart/portaudio)
awsome_add_thirdparty_subdirectory(thirdpart/ng-log)
add_library(awsome_nlohmann_json INTERFACE)
target_include_directories(awsome_nlohmann_json INTERFACE
    "${CMAKE_CURRENT_SOURCE_DIR}/thirdpart/json/include")
awsome_add_thirdparty_subdirectory(thirdpart/mbedtls)
set(MBEDTLS_FOUND TRUE)
set(MBEDTLS_INCLUDE_DIRS "${CMAKE_CURRENT_SOURCE_DIR}/thirdpart/mbedtls/include")
set(MBEDTLS_LIBRARIES MbedTLS::mbedtls)
awsome_add_thirdparty_subdirectory(thirdpart/IXWebSocket)

set(AWSOME_SHERPA_ONNX_ROOT
    "${CMAKE_CURRENT_SOURCE_DIR}/thirdpart/sherpa-onnx"
    CACHE PATH "Path to sherpa-onnx source tree or prebuilt package")
set(AWSOME_SHERPA_ONNX_TARGET "")
set(AWSOME_SHERPA_ONNX_INCLUDE_DIR "")
set(AWSOME_SHERPA_ONNX_BINARY_TARGETS
    sherpa-onnx
    sherpa-onnx-keyword-spotter
)
set(AWSOME_AVAILABLE_SHERPA_ONNX_BINARY_TARGETS "")

if(EXISTS "${AWSOME_SHERPA_ONNX_ROOT}/CMakeLists.txt")
    set(SHERPA_ONNX_ENABLE_PYTHON OFF CACHE BOOL "Disable sherpa-onnx Python" FORCE)
    set(SHERPA_ONNX_ENABLE_TESTS OFF CACHE BOOL "Disable sherpa-onnx tests" FORCE)
    set(SHERPA_ONNX_ENABLE_CHECK OFF CACHE BOOL "Disable sherpa-onnx checks" FORCE)
    set(SHERPA_ONNX_ENABLE_PORTAUDIO OFF CACHE BOOL "Disable sherpa-onnx PortAudio examples" FORCE)
    set(SHERPA_ONNX_ENABLE_BINARY ON CACHE BOOL "Build sherpa-onnx binaries" FORCE)
    set(SHERPA_ONNX_ENABLE_WEBSOCKET OFF CACHE BOOL "Disable sherpa-onnx websocket" FORCE)
    set(SHERPA_ONNX_ENABLE_TTS OFF CACHE BOOL "Disable sherpa-onnx TTS" FORCE)
    set(SHERPA_ONNX_ENABLE_SPEAKER_DIARIZATION OFF CACHE BOOL "Disable sherpa-onnx speaker diarization" FORCE)
    set(SHERPA_ONNX_BUILD_C_API_EXAMPLES OFF CACHE BOOL "Disable sherpa-onnx C API examples" FORCE)
    set(SHERPA_ONNX_LINK_LIBSTDCPP_STATICALLY OFF CACHE BOOL "Do not link libstdc++ statically into sherpa-onnx" FORCE)
    set(SHERPA_ONNX_USE_PRE_INSTALLED_ONNXRUNTIME_IF_AVAILABLE OFF CACHE BOOL "Use sherpa-onnx bundled ONNX Runtime" FORCE)
    set(_awsome_build_shared_libs_before_sherpa "${BUILD_SHARED_LIBS}")
    set(BUILD_SHARED_LIBS ON CACHE BOOL "Build sherpa-onnx as shared libraries" FORCE)
    awsome_add_thirdparty_subdirectory("${AWSOME_SHERPA_ONNX_ROOT}")
    set(BUILD_SHARED_LIBS "${_awsome_build_shared_libs_before_sherpa}" CACHE BOOL "Build third-party libraries as static libraries" FORCE)
    foreach(_awsome_sherpa_target sherpa-onnx-c-api sherpa-onnx-c-api-static)
        if(TARGET ${_awsome_sherpa_target})
            set(AWSOME_SHERPA_ONNX_TARGET ${_awsome_sherpa_target})
            set(AWSOME_SHERPA_ONNX_INCLUDE_DIR "${AWSOME_SHERPA_ONNX_ROOT}")
            break()
        endif()
    endforeach()
    foreach(_awsome_sherpa_binary_target IN LISTS AWSOME_SHERPA_ONNX_BINARY_TARGETS)
        if(TARGET ${_awsome_sherpa_binary_target})
            list(APPEND AWSOME_AVAILABLE_SHERPA_ONNX_BINARY_TARGETS
                ${_awsome_sherpa_binary_target})
        endif()
    endforeach()
    if(AWSOME_AVAILABLE_SHERPA_ONNX_BINARY_TARGETS)
        add_custom_target(awsome_sherpa_onnx_tools ALL
            DEPENDS ${AWSOME_AVAILABLE_SHERPA_ONNX_BINARY_TARGETS})
    endif()
elseif(EXISTS "${AWSOME_SHERPA_ONNX_ROOT}")
    find_path(AWSOME_SHERPA_ONNX_INCLUDE_DIR
        NAMES sherpa-onnx/c-api/c-api.h
        PATHS
            "${AWSOME_SHERPA_ONNX_ROOT}/include"
            "${AWSOME_SHERPA_ONNX_ROOT}"
        NO_DEFAULT_PATH)
    find_library(AWSOME_SHERPA_ONNX_LIBRARY
        NAMES sherpa-onnx-c-api
        PATHS
            "${AWSOME_SHERPA_ONNX_ROOT}/lib"
            "${AWSOME_SHERPA_ONNX_ROOT}/lib64"
            "${AWSOME_SHERPA_ONNX_ROOT}/build/lib"
            "${AWSOME_SHERPA_ONNX_ROOT}/build/lib64"
        NO_DEFAULT_PATH)
    if(AWSOME_SHERPA_ONNX_INCLUDE_DIR AND AWSOME_SHERPA_ONNX_LIBRARY)
        add_library(awsome_sherpa_onnx_c_api UNKNOWN IMPORTED)
        set_target_properties(awsome_sherpa_onnx_c_api PROPERTIES
            IMPORTED_LOCATION "${AWSOME_SHERPA_ONNX_LIBRARY}"
            INTERFACE_INCLUDE_DIRECTORIES "${AWSOME_SHERPA_ONNX_INCLUDE_DIR}")
        set(AWSOME_SHERPA_ONNX_TARGET awsome_sherpa_onnx_c_api)
    endif()
endif()

if(AWSOME_SHERPA_ONNX_TARGET)
    message(STATUS "sherpa-onnx wake word support enabled: ${AWSOME_SHERPA_ONNX_TARGET}")
else()
    message(STATUS "sherpa-onnx wake word support disabled; put sherpa-onnx under thirdpart/sherpa-onnx to enable it")
endif()

include_directories(
    thirdpart/webrtc_vad/include
    thirdpart/webrtc_aec3
    ${SNDFILE_INCLUDE_DIRS}
    ${OPUS_INCLUDE_DIRS}
)

# ================= 编译业务库 core_lib =================
file(GLOB_RECURSE CORE_SOURCES CONFIGURE_DEPENDS "src/*.cpp")
list(REMOVE_ITEM CORE_SOURCES "${CMAKE_CURRENT_SOURCE_DIR}/src/main.cpp")

add_library(core_lib STATIC ${CORE_SOURCES})
target_include_directories(core_lib
    PUBLIC "include"
    PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src"
    PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src/voice_dialog"
)
target_link_libraries(core_lib PUBLIC 
    ng-log::ng-log 
    webrtc_aec3 
    awsome_nlohmann_json
    ixwebsocket::ixwebsocket
    MbedTLS::mbedtls
    portaudio 
    OpenMP::OpenMP_CXX 
    ${SNDFILE_LIBRARIES}
    ${OPUS_LIBRARIES}
    ${CMAKE_DL_LIBS}
)
if(AWSOME_SHERPA_ONNX_TARGET)
    target_link_libraries(core_lib PUBLIC ${AWSOME_SHERPA_ONNX_TARGET})
    target_compile_definitions(core_lib PUBLIC AWSOME_WITH_SHERPA_ONNX=1)
    if(AWSOME_SHERPA_ONNX_INCLUDE_DIR)
        target_include_directories(core_lib PUBLIC "${AWSOME_SHERPA_ONNX_INCLUDE_DIR}")
    endif()
endif()

# 设置 core_lib 的 RPATH 为当前目录，方便它找旁边的 webrtc 等库
set_target_properties(core_lib PROPERTIES INSTALL_RPATH "${AWSOME_LIB_INSTALL_RPATH}")
target_compile_options(core_lib PRIVATE -O3 -msse4.1)

# ================= 编译主程序 =================
add_executable(bxi-voice src/main.cpp)
target_link_libraries(bxi-voice PRIVATE core_lib)
# 设置主程序的 RPATH 去上一级 lib 找库
set_target_properties(bxi-voice PROPERTIES INSTALL_RPATH "${AWSOME_EXE_INSTALL_RPATH}")

if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/mcp_plugins/example_device_tools.cpp")
    add_library(example_device_tools MODULE mcp_plugins/example_device_tools.cpp)
    target_include_directories(example_device_tools PRIVATE "include")
    set_target_properties(example_device_tools PROPERTIES
        PREFIX ""
        LIBRARY_OUTPUT_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/mcp_plugins")
endif()

# # ================= 测试程序 =================
add_subdirectory(tests/test_record)
add_subdirectory(tests/test_aec)
add_subdirectory(tests/test_doubao)
add_subdirectory(tests/test_downsample)

# ================= 安装规则 =================

set(AWSOME_INSTALL_BINDIR "bin" CACHE STRING "Executable install directory")
set(AWSOME_INSTALL_LIBDIR "lib" CACHE STRING "Runtime library install directory")
set(AWSOME_INSTALL_CONFIGDIR "config" CACHE STRING "Config install directory")
set(AWSOME_INSTALL_MCP_PLUGIN_DIR "mcp_plugins" CACHE STRING "Native MCP plugin install directory")
set(AWSOME_INSTALL_MCP_PY_DIR "mcp_plugins_py" CACHE STRING "Python MCP plugin install directory")
set(AWSOME_INSTALL_WAV_DIR "wavs" CACHE STRING "WAV asset install directory")
set(AWSOME_INSTALL_MODEL_DIR "models" CACHE STRING "Model asset install directory")
set(AWSOME_INSTALL_LOG_DIR "logs" CACHE STRING "Log directory created during install")

set(AWSOME_CONFIG_SECRET_KEYS
    "api_key"
    "volc_websearch_api_key"
    "volc_websearch_bot_id"
    "X-Api-App-ID"
    "X-Api-Access-Key"
    "X-Api-Robot-Key"
    "X-Api-Resource-Id"
    "X-Api-App-Key"
    "X-Api-Connect-Id"
)

function(awsome_install_runtime_targets output_files_var)
    set(_runtime_files)

    foreach(_target IN LISTS ARGN)
        if(NOT TARGET "${_target}")
            continue()
        endif()

        set_target_properties("${_target}" PROPERTIES
            INSTALL_RPATH "${AWSOME_EXE_INSTALL_RPATH}")
        if(UNIX AND NOT APPLE)
            target_link_options("${_target}" PRIVATE "LINKER:--disable-new-dtags")
        endif()
        install(TARGETS "${_target}"
            RUNTIME DESTINATION "${AWSOME_INSTALL_BINDIR}")

        list(APPEND _runtime_files "$<TARGET_FILE:${_target}>")
    endforeach()

    set(${output_files_var} "${_runtime_files}" PARENT_SCOPE)
endfunction()

function(awsome_install_runtime_dependencies runtime_files_var)
    set(_runtime_files "${${runtime_files_var}}")

    install(CODE "set(_awsome_runtime_executables [==[${_runtime_files}]==])")
    install(CODE "set(_awsome_runtime_libdir [==[${AWSOME_INSTALL_LIBDIR}]==])")
    install(CODE [=[
        if(_awsome_runtime_executables)
            if(WIN32)
                set(_awsome_pre_exclude
                    "api-ms-.*"
                    "ext-ms-.*")
                set(_awsome_post_exclude
                    ".*[Ww][Ii][Nn][Dd][Oo][Ww][Ss][/\\\\][Ss][Yy][Ss][Tt][Ee][Mm]32[/\\\\].*")
            elseif(APPLE)
                set(_awsome_pre_exclude)
                set(_awsome_post_exclude
                    "^/System/Library/.*"
                    "^/usr/lib/.*")
            else()
                set(_awsome_pre_exclude
                    "linux-vdso\\.so.*"
                    "ld-linux.*")
                set(_awsome_post_exclude
                    "^/lib.*/ld-linux.*"
                    "^/lib.*/libc\\.so.*"
                    "^/lib.*/libm\\.so.*"
                    "^/lib.*/libdl\\.so.*"
                    "^/lib.*/libpthread\\.so.*"
                    "^/lib.*/librt\\.so.*"
                    "^/lib.*/libresolv\\.so.*"
                    "^/usr/lib.*/ld-linux.*"
                    "^/usr/lib.*/libc\\.so.*"
                    "^/usr/lib.*/libm\\.so.*"
                    "^/usr/lib.*/libdl\\.so.*"
                    "^/usr/lib.*/libpthread\\.so.*"
                    "^/usr/lib.*/librt\\.so.*"
                    "^/usr/lib.*/libresolv\\.so.*")
            endif()

            file(GET_RUNTIME_DEPENDENCIES
                EXECUTABLES ${_awsome_runtime_executables}
                RESOLVED_DEPENDENCIES_VAR _awsome_resolved_deps
                UNRESOLVED_DEPENDENCIES_VAR _awsome_unresolved_deps
                PRE_EXCLUDE_REGEXES ${_awsome_pre_exclude}
                POST_EXCLUDE_REGEXES ${_awsome_post_exclude})

            set(_awsome_runtime_libdir_full
                "${CMAKE_INSTALL_PREFIX}/${_awsome_runtime_libdir}")
            file(MAKE_DIRECTORY "${_awsome_runtime_libdir_full}")
            foreach(_awsome_dep IN LISTS _awsome_resolved_deps)
                get_filename_component(_awsome_dep_name "${_awsome_dep}" NAME)
                if(NOT EXISTS "${_awsome_runtime_libdir_full}/${_awsome_dep_name}")
                    file(INSTALL
                        DESTINATION "${_awsome_runtime_libdir_full}"
                        TYPE SHARED_LIBRARY
                        FOLLOW_SYMLINK_CHAIN
                        FILES "${_awsome_dep}")
                endif()
            endforeach()

            if(_awsome_unresolved_deps)
                list(JOIN _awsome_unresolved_deps ", " _awsome_unresolved_text)
                message(WARNING
                    "Unresolved runtime dependencies: ${_awsome_unresolved_text}")
            endif()
        endif()
    ]=])
endfunction()

function(awsome_install_sanitized_config_tree source_dir destination)
    if(NOT EXISTS "${source_dir}")
        return()
    endif()

    install(CODE "set(_awsome_config_source_dir [==[${source_dir}]==])")
    install(CODE "set(_awsome_config_destination [==[${destination}]==])")
    install(CODE "set(_awsome_config_secret_keys [==[${AWSOME_CONFIG_SECRET_KEYS}]==])")
    install(CODE [=[
        function(_awsome_install_config_file source_file target_file)
            file(READ "${source_file}" _awsome_config_content)
            foreach(_awsome_secret_key IN LISTS _awsome_config_secret_keys)
                string(REGEX REPLACE
                    "(\"${_awsome_secret_key}\"[ \t\r\n]*:[ \t\r\n]*)\"([^\"\\\\]|\\\\.)*\""
                    "\\1\"\""
                    _awsome_config_content
                    "${_awsome_config_content}")
            endforeach()

            get_filename_component(_awsome_target_dir "${target_file}" DIRECTORY)
            file(MAKE_DIRECTORY "${_awsome_target_dir}")
            file(WRITE "${target_file}" "${_awsome_config_content}")
        endfunction()

        set(_awsome_config_install_dir
            "${CMAKE_INSTALL_PREFIX}/${_awsome_config_destination}")
        file(MAKE_DIRECTORY "${_awsome_config_install_dir}")
        file(GLOB _awsome_config_files "${_awsome_config_source_dir}/*")
        foreach(_awsome_config_file IN LISTS _awsome_config_files)
            if(IS_DIRECTORY "${_awsome_config_file}")
                continue()
            endif()

            get_filename_component(_awsome_config_name "${_awsome_config_file}" NAME)
            if(_awsome_config_name MATCHES "\\.json$")
                _awsome_install_config_file(
                    "${_awsome_config_file}"
                    "${_awsome_config_install_dir}/${_awsome_config_name}")
            else()
                file(INSTALL
                    DESTINATION "${_awsome_config_install_dir}"
                    TYPE FILE
                    FILES "${_awsome_config_file}")
            endif()
        endforeach()
    ]=])
endfunction()

function(awsome_install_optional_directory source_dir destination)
    if(EXISTS "${source_dir}")
        install(DIRECTORY "${source_dir}/" DESTINATION "${destination}")
    endif()
endfunction()

function(awsome_install_python_directory source_dir destination)
    if(EXISTS "${source_dir}")
        install(DIRECTORY "${source_dir}/"
            DESTINATION "${destination}"
            PATTERN "__pycache__" EXCLUDE
            PATTERN "*.pyc" EXCLUDE)
    endif()
endfunction()

function(awsome_install_directory_or_create source_dir destination)
    if(EXISTS "${source_dir}")
        install(DIRECTORY "${source_dir}/" DESTINATION "${destination}")
    else()
        install(CODE "file(MAKE_DIRECTORY \"\${CMAKE_INSTALL_PREFIX}/${destination}\")")
    endif()
endfunction()

function(awsome_create_install_directory destination)
    install(CODE "file(MAKE_DIRECTORY \"\${CMAKE_INSTALL_PREFIX}/${destination}\")")
endfunction()

# 运行时入口：主程序、调试工具，以及 sherpa-onnx 自带命令行工具。

set(AWSOME_RUNTIME_TARGETS
    bxi-voice
    test_record
    test_aec
    test_doubao
    test_downsample
)
list(APPEND AWSOME_RUNTIME_TARGETS ${AWSOME_AVAILABLE_SHERPA_ONNX_BINARY_TARGETS})

awsome_install_runtime_targets(
    AWSOME_RUNTIME_EXECUTABLE_FILES
    ${AWSOME_RUNTIME_TARGETS})
awsome_install_runtime_dependencies(AWSOME_RUNTIME_EXECUTABLE_FILES)

# 插件、配置和资源。

if(TARGET example_device_tools)
    install(TARGETS example_device_tools
        LIBRARY DESTINATION "${AWSOME_INSTALL_MCP_PLUGIN_DIR}")
endif()
awsome_install_sanitized_config_tree(
    "${CMAKE_CURRENT_SOURCE_DIR}/config"
    "${AWSOME_INSTALL_CONFIGDIR}")
awsome_install_python_directory(
    "${CMAKE_CURRENT_SOURCE_DIR}/mcp_plugins_py"
    "${AWSOME_INSTALL_MCP_PY_DIR}")
awsome_install_directory_or_create(
    "${CMAKE_CURRENT_SOURCE_DIR}/wavs"
    "${AWSOME_INSTALL_WAV_DIR}")
awsome_install_optional_directory(
    "${CMAKE_CURRENT_SOURCE_DIR}/models"
    "${AWSOME_INSTALL_MODEL_DIR}")
awsome_create_install_directory("${AWSOME_INSTALL_LOG_DIR}")
