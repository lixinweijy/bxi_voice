cmake_minimum_required(VERSION 3.16)
project(awsome_doubao2)

# ================= 设置项 =================
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

# 核心：部署相关的 RPATH 设置
set(CMAKE_SKIP_BUILD_RPATH FALSE)
set(CMAKE_BUILD_WITH_INSTALL_RPATH FALSE) 
set(CMAKE_INSTALL_RPATH_USE_LINK_PATH TRUE)

add_definitions(-DRTC_DISABLE_LOGGING)

# ================= 导入第三方库 =================
find_package(OpenMP REQUIRED)
find_package(PkgConfig REQUIRED)
pkg_check_modules(SNDFILE REQUIRED sndfile)
find_package(OpenSSL REQUIRED)

# 添加子项目
add_subdirectory(thirdpart/webrtc_aec3)
add_subdirectory(thirdpart/boost)
add_subdirectory(thirdpart/portaudio)
add_subdirectory(thirdpart/ng-log)

include_directories(
    thirdpart/webrtc_vad/include
    thirdpart/webrtc_aec3
    ${SNDFILE_INCLUDE_DIRS}
)

# ================= 编译业务库 core_lib =================
file(GLOB_RECURSE CORE_SOURCES CONFIGURE_DEPENDS "src/*.cpp")
list(REMOVE_ITEM CORE_SOURCES "${CMAKE_CURRENT_SOURCE_DIR}/src/main.cpp")

add_library(core_lib SHARED ${CORE_SOURCES})
target_include_directories(core_lib PUBLIC "include")
target_link_libraries(core_lib PUBLIC 
    ng-log::ng-log 
    webrtc_aec3 
    OpenSSL::SSL 
    OpenSSL::Crypto 
    Boost::json 
    Boost::system 
    Boost::beast 
    Boost::uuid 
    Boost::circular_buffer 
    Boost::program_options 
    portaudio 
    OpenMP::OpenMP_CXX 
    ${SNDFILE_LIBRARIES}
)

# 设置 core_lib 的 RPATH 为当前目录，方便它找旁边的 webrtc 等库
set_target_properties(core_lib PROPERTIES INSTALL_RPATH "$ORIGIN")
target_compile_options(core_lib PRIVATE -O3 -msse4.1)
# ================= 编译主程序 =================
add_executable(awsome_doubao2 src/main.cpp)
target_link_libraries(awsome_doubao2 PRIVATE core_lib)
# 设置主程序的 RPATH 去上一级 lib 找库
set_target_properties(awsome_doubao2 PROPERTIES INSTALL_RPATH "$ORIGIN/../lib")

# ================= 递归安装依赖 (关键步骤) =================

# 1. 定义需要打入包内的所有第三方库 Target
set(DEPLOY_TARGETS 
    awsome_doubao2 
    core_lib 
    webrtc_aec3 
    webrtc_audio_processing 
    webrtc_common_audio 
    webrtc_api 
    webrtc_base 
    webrtc_sw 
    pffft 
    rnnoise
    portaudio
    boost_json
    boost_system
    boost_beast 
    boost_uuid 
    boost_circular_buffer 
    boost_program_options 
)

# 2. 批量设置这些库的 RPATH 并执行安装
foreach(tgt ${DEPLOY_TARGETS})
    if(TARGET ${tgt})
        # 统一设置 INSTALL_RPATH，如果是 exe 则特殊处理
        if(${tgt} STREQUAL "awsome_doubao2")
            set_target_properties(${tgt} PROPERTIES INSTALL_RPATH "$ORIGIN/../lib")
            install(TARGETS ${tgt} RUNTIME DESTINATION bin)
        else()
            set_target_properties(${tgt} PROPERTIES INSTALL_RPATH "$ORIGIN")
            install(TARGETS ${tgt} LIBRARY DESTINATION lib ARCHIVE DESTINATION lib)
        endif()
    endif()
endforeach()

# 这样别人机器上没装这些开发库也能跑
# find_library(SNDFILE_ABS_PATH NAMES ${SNDFILE_LIBRARIES} HINTS ${SNDFILE_LIBRARY_DIRS})
# if(SNDFILE_ABS_PATH)
#     install(FILES ${SNDFILE_ABS_PATH} DESTINATION lib)
#     message(STATUS "Found sndfile at: ${SNDFILE_ABS_PATH}")
# else()
#     message(WARNING "Could not find absolute path for sndfile, installation might fail")
# endif()
# install(FILES ${OPENSSL_SSL_LIBRARY} ${OPENSSL_CRYPTO_LIBRARY} DESTINATION lib)

if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/config")
    install(DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/config/" DESTINATION config)
endif()
install(CODE "execute_process(COMMAND ${CMAKE_COMMAND} -E make_directory \"\${CMAKE_INSTALL_PREFIX}/logs\")")
install(CODE "execute_process(COMMAND ${CMAKE_COMMAND} -E make_directory \"\${CMAKE_INSTALL_PREFIX}/wavs\")")
# # ================= 测试程序 =================
add_subdirectory(tests/test_record)
add_subdirectory(tests/test_aec)
add_subdirectory(tests/test_doubao)
add_subdirectory(tests/test_downsample)