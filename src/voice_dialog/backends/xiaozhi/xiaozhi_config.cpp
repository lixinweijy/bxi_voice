#include "xiaozhi_config_reader.hpp"

namespace konodoki
{

namespace
{
nlohmann::json object_field(nlohmann::json const &obj, char const *key)
{
    if (!obj.is_object())
        return {};
    auto value = obj.find(key);
    if (value == obj.end() || !value->is_object())
        return {};
    return *value;
}

std::string string_field(nlohmann::json const &obj, char const *key,
                         std::string fallback = {})
{
    if (!obj.is_object())
        return fallback;
    auto value = obj.find(key);
    if (value == obj.end() || !value->is_string())
        return fallback;
    return value->get<std::string>();
}

bool bool_field(nlohmann::json const &obj, char const *key, bool fallback)
{
    if (!obj.is_object())
        return fallback;
    auto value = obj.find(key);
    if (value == obj.end() || !value->is_boolean())
        return fallback;
    return value->get<bool>();
}

int int_field(nlohmann::json const &obj, char const *key, int fallback)
{
    if (!obj.is_object())
        return fallback;
    auto value = obj.find(key);
    if (value == obj.end())
        return fallback;
    if (value->is_number_integer() || value->is_number_unsigned())
        return value->get<int>();
    return fallback;
}

nlohmann::json const &provider_object(nlohmann::json const &config,
                                      char const *key)
{
    if (!config.is_object())
        return config;
    auto nested = config.find(key);
    return nested != config.end() && nested->is_object() ? *nested : config;
}

XiaozhiConnectionConfig
read_xiaozhi_connection_config(nlohmann::json const &connection_json)
{
    auto const &config = provider_object(connection_json, "xiaozhi");
    XiaozhiConnectionConfig cfg;
    cfg.ota_host = string_field(config, "ota_host");
    cfg.ota_port = string_field(config, "ota_port");
    cfg.device_id = string_field(config, "device_id");
    cfg.ip = string_field(config, "ip", cfg.ip);
    cfg.protocol_version =
        string_field(config, "protocol_version", cfg.protocol_version);
    cfg.tls_version = string_field(config, "tls_version");
    if (auto tls = config.find("tls"); tls != config.end() &&
                                     tls->is_object()) {
        cfg.tls_version = string_field(*tls, "version", cfg.tls_version);
    }
    return cfg;
}

nlohmann::json xiaozhi_session_object(nlohmann::json const &session_json)
{
    if (!session_json.is_object()) {
        return {};
    }
    if (auto xiaozhi_session = session_json.find("xiaozhi_session");
        xiaozhi_session != session_json.end() &&
        xiaozhi_session->is_object()) {
        return *xiaozhi_session;
    }
    if (auto xiaozhi = session_json.find("xiaozhi");
        xiaozhi != session_json.end() && xiaozhi->is_object()) {
        return *xiaozhi;
    }
    return {};
}

XiaozhiProtocolConfig
read_xiaozhi_protocol_config(nlohmann::json const &session_json)
{
    auto session = xiaozhi_session_object(session_json);
    auto audio = object_field(session, "audio_params");
    auto features = object_field(session, "features");

    XiaozhiProtocolConfig cfg;
    cfg.version = int_field(session, "version", cfg.version);
    cfg.transport = string_field(session, "transport", cfg.transport);
    cfg.features_mcp = bool_field(features, "mcp", cfg.features_mcp);
    cfg.audio_params.format =
        string_field(audio, "format", cfg.audio_params.format);
    cfg.audio_params.sample_rate =
        int_field(audio, "sample_rate", cfg.audio_params.sample_rate);
    cfg.audio_params.channels =
        int_field(audio, "channels", cfg.audio_params.channels);
    cfg.audio_params.frame_duration_ms =
        int_field(audio, "frame_duration",
                  cfg.audio_params.frame_duration_ms);

    auto tts = object_field(session_json, "tts");
    auto audio_config = object_field(tts, "audio_config");
    cfg.tts_sample_rate =
        int_field(audio_config, "sample_rate", cfg.tts_sample_rate);
    return cfg;
}
} // namespace

XiaozhiBackendConnectionConfig
read_xiaozhi_backend_connection_config(nlohmann::json const &connection_json,
                                       nlohmann::json const &session_json)
{
    return XiaozhiBackendConnectionConfig(
        read_xiaozhi_connection_config(connection_json),
        read_xiaozhi_protocol_config(session_json));
}

XiaozhiTurnConfig
read_xiaozhi_turn_config(nlohmann::json const &session_json)
{
    XiaozhiTurnConfig cfg;
    auto session = xiaozhi_session_object(session_json);
    cfg.session_id = string_field(session, "session_id", cfg.session_id);
    cfg.listen_mode = string_field(session, "listen_mode", cfg.listen_mode);
    return cfg;
}

} // namespace konodoki
