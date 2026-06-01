#include "BaiduProtocolCodec.hpp"

#include <utility>

namespace konodoki
{

namespace
{
std::string base64_encode(uint8_t const *data, size_t size)
{
    static constexpr char kTable[] =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    out.reserve(((size + 2) / 3) * 4);

    for (size_t i = 0; i < size; i += 3) {
        uint32_t value = data[i] << 16;
        if (i + 1 < size)
            value |= data[i + 1] << 8;
        if (i + 2 < size)
            value |= data[i + 2];

        out.push_back(kTable[(value >> 18) & 0x3f]);
        out.push_back(kTable[(value >> 12) & 0x3f]);
        out.push_back(i + 1 < size ? kTable[(value >> 6) & 0x3f] : '=');
        out.push_back(i + 2 < size ? kTable[value & 0x3f] : '=');
    }

    return out;
}

std::vector<uint8_t> base64_decode(std::string const &input)
{
    static constexpr signed char kDecode[] = {
        -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1,
        -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1,
        -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, 62, -1, -1, -1, 63,
        52, 53, 54, 55, 56, 57, 58, 59, 60, 61, -1, -1, -1, -2, -1, -1,
        -1, 0,  1,  2,  3,  4,  5,  6,  7,  8,  9,  10, 11, 12, 13, 14,
        15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, -1, -1, -1, -1, -1,
        -1, 26, 27, 28, 29, 30, 31, 32, 33, 34, 35, 36, 37, 38, 39, 40,
        41, 42, 43, 44, 45, 46, 47, 48, 49, 50, 51
    };

    std::vector<uint8_t> out;
    int value = 0;
    int bits = -8;
    for (unsigned char c : input) {
        if (c == '=')
            break;
        if (c > 127)
            continue;
        int decoded = kDecode[c];
        if (decoded < 0)
            continue;
        value = (value << 6) + decoded;
        bits += 6;
        if (bits >= 0) {
            out.push_back(static_cast<uint8_t>((value >> bits) & 0xff));
            bits -= 8;
        }
    }
    return out;
}

std::string string_field(nlohmann::json const &obj, char const *key)
{
    if (!obj.is_object())
        return {};
    auto value = obj.find(key);
    if (value == obj.end() || !value->is_string())
        return {};
    return value->get<std::string>();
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

nlohmann::json make_baidu_audio_append_event(int16_t const *pcm,
                                             size_t sample_count)
{
    auto const *bytes = reinterpret_cast<uint8_t const *>(pcm);
    std::string audio = base64_encode(bytes, sample_count * sizeof(int16_t));

    nlohmann::json event;
    event["type"] = "input_audio_buffer.append";
    event["audio"] = std::move(audio);
    return event;
}

nlohmann::json make_baidu_session_update_event(BaiduTurnConfig const &config)
{
    nlohmann::json turn_detection;
    turn_detection["type"] = config.turn_detection_type;

    nlohmann::json transcription;
    transcription["model"] = config.input_audio_transcription_model;

    nlohmann::json session;
    session["input_audio_format"] = config.input_audio_format;
    session["output_audio_format"] = config.output_audio_format;
    session["turn_detection"] = std::move(turn_detection);
    session["input_audio_transcription"] = std::move(transcription);

    nlohmann::json event;
    event["type"] = "session.update";
    event["session"] = std::move(session);
    return event;
}

BaiduDecodedEvent decode_baidu_event(std::string const &message)
{
    nlohmann::json value = nlohmann::json::parse(message);
    if (!value.is_object()) {
        return {};
    }

    BaiduDecodedEvent event;
    std::string type = string_field(value, "type");

    if (type == "input_audio_buffer.speech_started") {
        event.type = BaiduEventType::SpeechStarted;
    } else if (type == "input_audio_buffer.speech_stopped") {
        event.type = BaiduEventType::SpeechStopped;
    } else if (type ==
               "conversation.item.input_audio_transcription.completed") {
        event.type = BaiduEventType::TranscriptionCompleted;
        event.text = string_field(value, "transcript");
    } else if (type == "response.audio.delta") {
        event.type = BaiduEventType::AudioDelta;
        std::string delta = string_field(value, "delta");
        if (!delta.empty()) {
            event.audio = base64_decode(delta);
        }
    } else if (type == "response.audio.done") {
        event.type = BaiduEventType::AudioDone;
    } else if (type == "response.audio_transcript.delta" ||
               type == "response.text.delta") {
        event.type = BaiduEventType::ResponseTextDelta;
        event.text = string_field(value, "delta");
    } else if (type == "response.audio_transcript.done" ||
               type == "response.text.done") {
        event.type = BaiduEventType::ResponseTextDone;
        event.text = string_field(value, "transcript");
        if (event.text.empty()) {
            event.text = string_field(value, "text");
        }
    } else if (type == "response.done") {
        event.type = BaiduEventType::ResponseDone;
        auto usage = object_field(value, "usage");
        if (!usage.empty()) {
            event.usage_json = usage.dump();
        }
    } else if (type == "error") {
        event.type = BaiduEventType::Error;
        event.text = message;
    }

    return event;
}

} // namespace konodoki
