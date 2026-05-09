#include "voice_dialog/backends/baidu/BaiduSession.hpp"

#include <boost/json/parse.hpp>
#include <boost/json/serialize.hpp>
#include <cstring>
#include <ng-log/logging.h>
#include <stdexcept>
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

std::string string_field(boost::json::object const &obj, char const *key)
{
    auto *value = obj.if_contains(key);
    if (!value || !value->is_string())
        return {};
    return std::string(value->as_string().c_str());
}

boost::json::object object_field(boost::json::object const &obj,
                                 char const *key)
{
    auto *value = obj.if_contains(key);
    if (!value || !value->is_object())
        return {};
    return value->as_object();
}
} // namespace

BaiduSession::BaiduSession(boost::json::value &connection_config,
                           voice_dialog::VoiceDialogSessionOptions options)
    : transport_(connection_config)
    , options_(std::move(options))
{
    transport_.set_message_handler(
        [this](std::string message) { handle_message(std::move(message)); });
}

void BaiduSession::run()
{
    transport_.run();
}

void BaiduSession::stop()
{
    transport_.stop();
}

std::string BaiduSession::usage_report() const
{
    return usage_report_;
}

void BaiduSession::begin_backend_connection()
{
}

void BaiduSession::end_backend_connection()
{
}

void BaiduSession::begin_conversation(
    boost::json::value &session_config,
    std::function<void()> on_user_barge_in)
{
    on_user_barge_in_ = std::move(on_user_barge_in);
    transport_.write_json(make_default_session_update(session_config));
    if (!options_.hello_text.empty()) {
        send_greeting(options_.hello_text);
    }
}

void BaiduSession::end_conversation()
{
    boost::json::object event;
    event["type"] = "response.cancel";
    transport_.write_json(event);
}

void BaiduSession::send_greeting(std::string text)
{
    push_text_query(std::move(text));
}

void BaiduSession::send_microphone_frame(int16_t *pcm, size_t sample_count)
{
    auto *bytes = reinterpret_cast<uint8_t const *>(pcm);
    std::string audio = base64_encode(bytes, sample_count * sizeof(int16_t));

    boost::json::object event;
    event["type"] = "input_audio_buffer.append";
    event["audio"] = std::move(audio);
    transport_.write_json(event);
}

void BaiduSession::push_tts_text(bool first_chunk, bool last_chunk,
                                 std::string text)
{
    (void)first_chunk;
    (void)last_chunk;
    push_text_query(std::move(text));
}

void BaiduSession::push_text_query(std::string text)
{
    boost::json::object content;
    content["type"] = "input_text";
    content["text"] = std::move(text);

    boost::json::array content_array;
    content_array.emplace_back(std::move(content));

    boost::json::object item;
    item["type"] = "message";
    item["role"] = "user";
    item["content"] = std::move(content_array);

    boost::json::object event;
    event["type"] = "conversation.item.create";
    event["item"] = std::move(item);
    transport_.write_json(event);
    send_response_create();
}

void BaiduSession::push_external_context(std::string context_text)
{
    push_text_query(std::move(context_text));
}

void BaiduSession::notify_drop_current_tts_sentence()
{
    boost::json::object event;
    event["type"] = "response.cancel";
    transport_.write_json(event);
}

boost::json::object BaiduSession::make_default_session_update(
    boost::json::value &session_config) const
{
    boost::json::object session;
    if (session_config.is_object()) {
        auto const &root = session_config.as_object();
        if (auto *baidu_session = root.if_contains("baidu_session");
            baidu_session && baidu_session->is_object()) {
            session = baidu_session->as_object();
        } else if (auto *baidu = root.if_contains("baidu");
                   baidu && baidu->is_object()) {
            session = baidu->as_object();
        }
    }

    if (!session.contains("input_audio_format"))
        session["input_audio_format"] = "pcm16";
    if (!session.contains("output_audio_format"))
        session["output_audio_format"] = "pcm16";
    if (!session.contains("turn_detection")) {
        boost::json::object turn_detection;
        turn_detection["type"] = "server_vad";
        session["turn_detection"] = std::move(turn_detection);
    }
    if (!session.contains("input_audio_transcription")) {
        boost::json::object transcription;
        transcription["model"] = "default";
        session["input_audio_transcription"] = std::move(transcription);
    }

    boost::json::object event;
    event["type"] = "session.update";
    event["session"] = std::move(session);
    return event;
}

void BaiduSession::send_response_create()
{
    boost::json::object response;
    boost::json::array modalities;
    modalities.emplace_back("text");
    modalities.emplace_back("audio");
    response["modalities"] = std::move(modalities);

    boost::json::object event;
    event["type"] = "response.create";
    event["response"] = std::move(response);
    transport_.write_json(event);
}

void BaiduSession::handle_message(std::string message)
{
    try {
        boost::json::value value = boost::json::parse(message);
        if (!value.is_object())
            return;
        auto const &obj = value.as_object();
        std::string type = string_field(obj, "type");
        if (type == "input_audio_buffer.speech_started") {
            if (on_user_barge_in_)
                on_user_barge_in_();
            return;
        }

        if (type == "conversation.item.input_audio_transcription.completed") {
            std::string transcript = string_field(obj, "transcript");
            if (!transcript.empty() && options_.on_user_speech_end)
                options_.on_user_speech_end(transcript);
            return;
        }

        if (type == "response.audio.delta") {
            std::string delta = string_field(obj, "delta");
            if (!delta.empty() && options_.on_tts_audio)
                options_.on_tts_audio(base64_decode(delta));
            return;
        }

        if (type == "response.audio_transcript.delta" ||
            type == "response.text.delta") {
            response_text_buffer_ += string_field(obj, "delta");
            return;
        }

        if (type == "response.audio_transcript.done" ||
            type == "response.text.done") {
            std::string text = string_field(obj, "transcript");
            if (text.empty())
                text = string_field(obj, "text");
            if (text.empty())
                text = response_text_buffer_;
            response_text_buffer_.clear();
            if (!text.empty() && options_.on_model_response)
                options_.on_model_response(text);
            return;
        }

        if (type == "response.done") {
            if (!response_text_buffer_.empty() && options_.on_model_response) {
                options_.on_model_response(response_text_buffer_);
                response_text_buffer_.clear();
            }
            auto usage = object_field(obj, "usage");
            if (!usage.empty())
                usage_report_ = boost::json::serialize(usage);
            return;
        }

        if (type == "error") {
            LOG(ERROR) << "百度实时语音错误: " << message;
        }
    } catch (std::exception const &e) {
        LOG(ERROR) << "百度实时语音事件解析失败: " << e.what()
                   << " raw=" << message;
    }
}

} // namespace konodoki
