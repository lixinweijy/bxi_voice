#include "XiaozhiProtocolCodec.hpp"

#include <utility>

namespace konodoki
{

namespace
{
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

int int_field(nlohmann::json const &obj, char const *key, int fallback)
{
    if (!obj.is_object())
        return fallback;
    auto value = obj.find(key);
    if (value == obj.end() || !value->is_number_integer())
        return fallback;
    return value->get<int>();
}

nlohmann::json object_field(nlohmann::json const &obj, char const *key)
{
    if (!obj.is_object())
        return {};
    auto value = obj.find(key);
    if (value == obj.end() || !value->is_object())
        return {};
    return *value;
}
} // namespace

nlohmann::json make_xiaozhi_hello_event(
    XiaozhiProtocolConfig const &config)
{
    nlohmann::json features;
    features["mcp"] = config.features_mcp;

    nlohmann::json audio_params;
    audio_params["format"] = config.audio_params.format;
    audio_params["sample_rate"] = config.audio_params.sample_rate;
    audio_params["channels"] = config.audio_params.channels;
    audio_params["frame_duration"] = config.audio_params.frame_duration_ms;

    nlohmann::json event;
    event["type"] = "hello";
    event["version"] = config.version;
    event["transport"] = config.transport;
    event["features"] = std::move(features);
    event["audio_params"] = std::move(audio_params);
    return event;
}

nlohmann::json make_xiaozhi_listen_event(std::string const &session_id,
                                         std::string state,
                                         std::string mode)
{
    nlohmann::json event;
    event["session_id"] = session_id;
    event["type"] = "listen";
    event["state"] = std::move(state);
    if (!mode.empty())
        event["mode"] = std::move(mode);
    return event;
}

nlohmann::json make_xiaozhi_abort_event(std::string const &session_id,
                                        std::string reason)
{
    nlohmann::json event;
    event["session_id"] = session_id;
    event["type"] = "abort";
    if (!reason.empty())
        event["reason"] = std::move(reason);
    return event;
}

XiaozhiDecodedTextEvent decode_xiaozhi_text_event(
    std::string const &message)
{
    nlohmann::json value = nlohmann::json::parse(message);
    if (!value.is_object()) {
        return {};
    }

    XiaozhiDecodedTextEvent event;
    std::string type = string_field(value, "type");

    if (type == "hello") {
        event.type = XiaozhiTextEventType::Hello;
        auto audio_params = object_field(value, "audio_params");
        if (!audio_params.empty()) {
            event.has_audio_params = true;
            event.sample_rate = int_field(audio_params, "sample_rate", 0);
            event.channels = int_field(audio_params, "channels", 0);
        }
    } else if (type == "tts") {
        std::string state = string_field(value, "state");
        event.text = string_field(value, "text");
        if (state == "start") {
            event.type = XiaozhiTextEventType::TtsStart;
        } else if (state == "stop") {
            event.type = XiaozhiTextEventType::TtsStop;
        } else if (state == "sentence_start") {
            event.type = XiaozhiTextEventType::TtsSentenceStart;
        }
    } else if (type == "mcp") {
        event.type = XiaozhiTextEventType::Mcp;
        event.payload = object_field(value, "payload");
    } else if (type == "error") {
        event.type = XiaozhiTextEventType::Error;
        event.text = message;
    }

    return event;
}

} // namespace konodoki
