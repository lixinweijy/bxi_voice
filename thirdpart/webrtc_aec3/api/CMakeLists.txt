cmake_minimum_required(VERSION 3.5)
project(webrtc_api LANGUAGES CXX C)

include (../predefined.cmake)

include_directories(./ ../
)

set(WEBRTC_API_SOURCE_LIST
    # ./audio/audio_frame.cc
    ./audio/channel_layout.cc
    ./audio/echo_canceller3_config.cc
    # ./audio/echo_canceller3_config_json.cc
    # ./audio/echo_canceller3_factory.cc
    ./audio/echo_detector_creator.cc
    ./rtc_event_log/rtc_event_log.cc
    # ./rtp_headers.cc
    # ./rtp_packet_info.cc
    ./units/timestamp.cc
    ./units/time_delta.cc
)

add_library(webrtc_api STATIC ${WEBRTC_API_SOURCE_LIST})
