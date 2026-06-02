#pragma once

#include <string>
#include <utility>

namespace konodoki
{

struct XiaozhiConnectionConfig {
    std::string ota_host;
    std::string ota_port;
    std::string device_id;
    std::string ip{ "0.0.0.0" };
    std::string protocol_version{ "1" };
    std::string tls_version;
};

struct XiaozhiTurnConfig {
    std::string session_id;
    std::string listen_mode{ "auto" };
};

struct XiaozhiAudioParamsConfig {
    std::string format{ "opus" };
    int sample_rate{ 16000 };
    int channels{ 1 };
    int frame_duration_ms{ 60 };
};

struct XiaozhiProtocolConfig {
    int version{ 1 };
    std::string transport{ "websocket" };
    bool features_mcp{ true };
    XiaozhiAudioParamsConfig audio_params;
    int tts_sample_rate{ 24000 };
};

struct XiaozhiBackendConnectionConfig {
    XiaozhiBackendConnectionConfig() = default;
    XiaozhiBackendConnectionConfig(XiaozhiConnectionConfig connection_value,
                                   XiaozhiProtocolConfig protocol_value)
        : connection(std::move(connection_value))
        , protocol_config(std::move(protocol_value))
    {
    }

    XiaozhiConnectionConfig connection;
    XiaozhiProtocolConfig protocol_config;
};

} // namespace konodoki
