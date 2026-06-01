#include "DoubaoProtocolCodec.hpp"

#include <nlohmann/json.hpp>
#include <stdexcept>

namespace konodoki
{

namespace
{
nlohmann::json parse_payload_json(DoubaoBinaryPacket const &packet)
{
    std::string json_str(packet.payload.begin(), packet.payload.end());
    return nlohmann::json::parse(json_str);
}

std::string json_string(nlohmann::json const &obj, char const *key,
                        std::string fallback = {})
{
    if (!obj.is_object())
        return fallback;
    auto value = obj.find(key);
    if (value == obj.end() || !value->is_string())
        return fallback;
    return value->get<std::string>();
}

bool json_bool(nlohmann::json const &obj, char const *key, bool fallback)
{
    if (!obj.is_object())
        return fallback;
    auto value = obj.find(key);
    if (value == obj.end() || !value->is_boolean())
        return fallback;
    return value->get<bool>();
}

int64_t json_int64(nlohmann::json const &obj, char const *key)
{
    if (!obj.is_object())
        return 0;
    auto value = obj.find(key);
    if (value == obj.end() ||
        !(value->is_number_integer() || value->is_number_unsigned()))
        return 0;
    return value->get<int64_t>();
}
} // namespace

DoubaoBinaryPacket DoubaoProtocolCodec::command_packet(
    int event, int8_t serialization_method)
{
    DoubaoBinaryPacket packet = {
        .header = { .ProtocolVersion = 0b0001,
                    .HeaderSize = 0b0001,
                    .MessageType = 0b0001,
                    .MessageTypeSpecificFlags = 0b0100,
                    .SerializationMethod = serialization_method,
                    .CompressionMethod = 0b0000,
                    .Reserved = 0 },
        .option = { .event = event },
        .payload_size = 0,
        .payload = {}
    };
    return packet;
}

DoubaoBinaryPacket DoubaoProtocolCodec::audio_packet(int event)
{
    DoubaoBinaryPacket packet = {
        .header = { .ProtocolVersion = 0b0001,
                    .HeaderSize = 0b0001,
                    .MessageType = 0b0010,
                    .MessageTypeSpecificFlags = 0b0100,
                    .SerializationMethod = 0b0000,
                    .CompressionMethod = 0b0000,
                    .Reserved = 0 },
        .option = { .event = event },
        .payload_size = 0,
        .payload = {}
    };
    return packet;
}

void DoubaoProtocolCodec::attach_session_id(DoubaoBinaryPacket &packet,
                                            std::string const &session_id)
{
    packet.option.session_id.assign(session_id.begin(), session_id.end());
    packet.option.session_id_size =
        static_cast<uint32_t>(packet.option.session_id.size());
}

void DoubaoProtocolCodec::attach_json_payload(
    DoubaoBinaryPacket &packet, std::string const &json_payload)
{
    packet.payload.assign(json_payload.begin(), json_payload.end());
    packet.payload_size = static_cast<uint32_t>(packet.payload.size());
}

DoubaoBinaryPacket DoubaoProtocolCodec::start_connection()
{
    auto packet = command_packet(1);
    packet.payload = { '{', '}' };
    packet.payload_size = static_cast<uint32_t>(packet.payload.size());
    return packet;
}

DoubaoBinaryPacket DoubaoProtocolCodec::finish_connection()
{
    auto packet = command_packet(2);
    packet.payload = { '{', '}' };
    packet.payload_size = static_cast<uint32_t>(packet.payload.size());
    return packet;
}

DoubaoBinaryPacket DoubaoProtocolCodec::start_session(
    std::string const &session_id, std::string const &json_payload)
{
    auto packet = command_packet(100);
    attach_session_id(packet, session_id);
    attach_json_payload(packet, json_payload);
    return packet;
}

DoubaoBinaryPacket DoubaoProtocolCodec::finish_session(
    std::string const &session_id)
{
    auto packet = command_packet(102);
    attach_session_id(packet, session_id);
    packet.payload = { '{', '}' };
    packet.payload_size = static_cast<uint32_t>(packet.payload.size());
    return packet;
}

DoubaoBinaryPacket DoubaoProtocolCodec::hello(
    std::string const &session_id, std::string const &text)
{
    auto packet = command_packet(300);
    attach_session_id(packet, session_id);
    nlohmann::json payload = { { "content", text } };
    attach_json_payload(packet, payload.dump());
    return packet;
}

DoubaoBinaryPacket DoubaoProtocolCodec::audio(
    std::string const &session_id, int16_t const *pcm, size_t sample_count)
{
    auto packet = audio_packet(200);
    attach_session_id(packet, session_id);
    auto const *bytes = reinterpret_cast<uint8_t const *>(pcm);
    packet.payload.assign(bytes, bytes + sample_count * sizeof(int16_t));
    packet.payload_size = static_cast<uint32_t>(packet.payload.size());
    return packet;
}

DoubaoBinaryPacket DoubaoProtocolCodec::tts_text(
    std::string const &session_id, bool start, bool end,
    std::string const &text)
{
    auto packet = command_packet(500, 0);
    attach_session_id(packet, session_id);
    nlohmann::json payload = {
        { "start", start },
        { "content", text },
        { "end", end }
    };
    attach_json_payload(packet, payload.dump());
    return packet;
}

DoubaoBinaryPacket DoubaoProtocolCodec::text_query(
    std::string const &session_id, std::string const &text)
{
    auto packet = command_packet(501, 0);
    attach_session_id(packet, session_id);
    nlohmann::json payload = { { "content", text } };
    attach_json_payload(packet, payload.dump());
    return packet;
}

DoubaoBinaryPacket DoubaoProtocolCodec::external_context(
    std::string const &session_id, std::string const &text)
{
    auto packet = command_packet(502, 0);
    attach_session_id(packet, session_id);
    nlohmann::json payload = { { "external_rag", text } };
    attach_json_payload(packet, payload.dump());
    return packet;
}

std::optional<std::string>
DoubaoProtocolCodec::decode_session_started_dialog_id(
    DoubaoBinaryPacket const &packet)
{
    auto obj = parse_payload_json(packet);
    if (!obj.is_object())
        return std::nullopt;
    auto value = obj.find("dialog_id");
    if (value == obj.end() || !value->is_string())
        return std::nullopt;
    return value->get<std::string>();
}

std::optional<DoubaoProtocolCodec::UsageDelta>
DoubaoProtocolCodec::decode_usage(DoubaoBinaryPacket const &packet)
{
    auto obj = parse_payload_json(packet);
    if (!obj.is_object())
        return std::nullopt;
    auto usage = obj.find("usage");
    if (usage == obj.end() || !usage->is_object())
        return std::nullopt;

    UsageDelta delta;
    delta.input_text_tokens = json_int64(*usage, "input_text_tokens");
    delta.input_audio_tokens = json_int64(*usage, "input_audio_tokens");
    delta.output_text_tokens = json_int64(*usage, "output_text_tokens");
    delta.output_audio_tokens = json_int64(*usage, "output_audio_tokens");
    if (usage->contains("cached_text_tokens")) {
        delta.has_cached_text_tokens = true;
        delta.cached_text_tokens = json_int64(*usage, "cached_text_tokens");
    }
    return delta;
}

DoubaoProtocolCodec::TtsSentenceStart
DoubaoProtocolCodec::decode_tts_sentence_start(
    DoubaoBinaryPacket const &packet)
{
    auto obj = parse_payload_json(packet);
    if (!obj.is_object()) {
        throw std::runtime_error("JSON is not an object");
    }

    TtsSentenceStart event;
    event.type = json_string(obj, "tts_type", "unknown");
    event.text = json_string(obj, "text", "unknown");
    return event;
}

std::optional<std::string>
DoubaoProtocolCodec::decode_interim_asr_text(DoubaoBinaryPacket const &packet)
{
    auto obj = parse_payload_json(packet);
    if (!obj.is_object())
        return std::nullopt;
    auto results = obj.find("results");
    if (results == obj.end() || !results->is_array())
        return std::nullopt;

    std::optional<std::string> latest;
    for (auto const &item : *results) {
        if (!item.is_object())
            continue;
        if (json_bool(item, "is_interim", false)) {
            latest = json_string(item, "text");
        }
    }
    return latest;
}

std::optional<std::string>
DoubaoProtocolCodec::decode_chat_content(DoubaoBinaryPacket const &packet)
{
    auto obj = parse_payload_json(packet);
    if (!obj.is_object())
        return std::nullopt;
    auto content = obj.find("content");
    if (content == obj.end() || !content->is_string())
        return std::nullopt;
    return content->get<std::string>();
}

} // namespace konodoki
