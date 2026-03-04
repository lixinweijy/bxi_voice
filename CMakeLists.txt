cmake_minimum_required(VERSION 3.16)

project(awsome_doubao2)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)
add_definitions(-DRTC_DISABLE_LOGGING)
#导入openmp
find_package(OpenMP REQUIRED)
#导入webrtc
add_subdirectory(thirdpart/webrtc_aec3)
include_directories(thirdpart/webrtc_vad/include)
include_directories(thirdpart/webrtc_aec3)
#导入boost
add_subdirectory(thirdpart/boost)
#导入portaudio
add_subdirectory(thirdpart/portaudio)
#导入sndfile
find_package(PkgConfig REQUIRED)
pkg_check_modules(SNDFILE REQUIRED sndfile)
include_directories(${SNDFILE_INCLUDE_DIRS}) 
#openssl
find_package(OpenSSL REQUIRED)
#nglog
add_subdirectory(thirdpart/ng-log)

#将业务逻辑编译成库
file(GLOB_RECURSE CORE_SOURCES CONFIGURE_DEPENDS "src/*.cpp")
list(REMOVE_ITEM CORE_SOURCES "${CMAKE_CURRENT_SOURCE_DIR}/src/main.cpp")
add_library(core_lib SHARED ${CORE_SOURCES})
target_include_directories(core_lib PUBLIC "include" "")
target_link_libraries(core_lib PUBLIC ng-log::ng-log webrtc_aec3 OpenSSL::SSL OpenSSL::Crypto Boost::json Boost::system portaudio OpenMP::OpenMP_CXX ${SNDFILE_LIBRARIES})

#编译主程序
add_executable(awsome_doubao2 src/main.cpp)
target_link_libraries(awsome_doubao2 PRIVATE core_lib)

#编译测试程序
add_subdirectory(tests/test_record)
add_subdirectory(tests/test_aec)
add_subdirectory(tests/test_doubao)