#include "baidu_config_reader.hpp"

namespace konodoki
{

namespace
{
nlohmann::json const &provider_object(nlohmann::json const &config,
                                      char const *key)
{
    if (!config.is_object())
        return config;
    auto nested = config.find(key);
    return nested != config.end() && nested->is_object() ? *nested : config;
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
} // namespace

BaiduConnectionConfig
read_baidu_connection_config(nlohmann::json const &connection_json)
{
    auto const &config = provider_object(connection_json, "baidu");
    BaiduConnectionConfig cfg;
    cfg.host = string_field(config, "host", cfg.host);
    cfg.port = string_field(config, "port", cfg.port);
    cfg.target = string_field(config, "target", cfg.target);
    cfg.model = string_field(config, "model", cfg.model);
    cfg.access_token = string_field(config, "access_token");
    cfg.api_key = string_field(config, "api_key");
    cfg.authorization = string_field(config, "authorization");
    cfg.tls_version = string_field(config, "tls_version");
    if (auto tls = config.find("tls"); tls != config.end() &&
                                     tls->is_object()) {
        cfg.tls_version = string_field(*tls, "version", cfg.tls_version);
    }
    return cfg;
}

BaiduTurnConfig read_baidu_turn_config(nlohmann::json const &session_json)
{
    nlohmann::json session;
    if (session_json.is_object()) {
        if (auto baidu_session = session_json.find("baidu_session");
            baidu_session != session_json.end() &&
            baidu_session->is_object()) {
            session = *baidu_session;
        } else if (auto baidu = session_json.find("baidu");
                   baidu != session_json.end() && baidu->is_object()) {
            session = *baidu;
        }
    }

    BaiduTurnConfig cfg;
    cfg.input_audio_format =
        string_field(session, "input_audio_format", cfg.input_audio_format);
    cfg.output_audio_format =
        string_field(session, "output_audio_format", cfg.output_audio_format);

    auto turn_detection = session.find("turn_detection");
    if (turn_detection != session.end() && turn_detection->is_object()) {
        cfg.turn_detection_type = string_field(
            *turn_detection, "type", cfg.turn_detection_type);
    }

    auto transcription = session.find("input_audio_transcription");
    if (transcription != session.end() && transcription->is_object()) {
        cfg.input_audio_transcription_model = string_field(
            *transcription, "model", cfg.input_audio_transcription_model);
    }
    return cfg;
}

} // namespace konodoki
