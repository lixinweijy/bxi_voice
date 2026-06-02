#pragma once

#include <string>

namespace konodoki
{

struct BaiduConnectionConfig {
    std::string host{ "aip.baidubce.com" };
    std::string port{ "443" };
    std::string target{ "/ws/2.0/speech/v1/realtime" };
    std::string model{ "audio-realtime-far" };
    std::string access_token;
    std::string api_key;
    std::string authorization;
    std::string tls_version;
};

struct BaiduTurnConfig {
    std::string input_audio_format{ "pcm16" };
    std::string output_audio_format{ "pcm16" };
    std::string turn_detection_type{ "server_vad" };
    std::string input_audio_transcription_model{ "default" };
};

} // namespace konodoki
