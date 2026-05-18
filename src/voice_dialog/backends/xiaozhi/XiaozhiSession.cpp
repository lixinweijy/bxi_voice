#include "voice_dialog/backends/xiaozhi/XiaozhiSession.hpp"

#include <algorithm>
#include <boost/json/parse.hpp>
#include <boost/json/serialize.hpp>
#include <cstring>
#include <iostream>
#include <ng-log/logging.h>
#include <opus/opus.h>
#include <stdexcept>
#include <utility>

namespace konodoki
{

namespace
{
constexpr int kPublicPcmSampleRate = 16000;
constexpr int kPublicPcmChannels = 1;
constexpr int kMaxOpusPacketBytes = 4000;

std::string string_field(boost::json::object const &obj, char const *key,
                         std::string fallback = {})
{
    auto *value = obj.if_contains(key);
    if (!value || !value->is_string())
        return fallback;
    return std::string(value->as_string().c_str());
}

int int_field(boost::json::object const &obj, char const *key, int fallback)
{
    auto *value = obj.if_contains(key);
    if (!value || !value->is_int64())
        return fallback;
    return static_cast<int>(value->as_int64());
}

bool bool_field(boost::json::object const &obj, char const *key, bool fallback)
{
    auto *value = obj.if_contains(key);
    if (!value || !value->is_bool())
        return fallback;
    return value->as_bool();
}

boost::json::object object_field(boost::json::object const &obj,
                                 char const *key)
{
    auto *value = obj.if_contains(key);
    if (!value || !value->is_object())
        return {};
    return value->as_object();
}

boost::json::object xiaozhi_session_config(boost::json::value const &config)
{
    if (!config.is_object())
        return {};

    auto const &root = config.as_object();
    if (auto *session = root.if_contains("session");
        session && session->is_object()) {
        auto const &session_obj = session->as_object();
        if (auto *xiaozhi_session =
                session_obj.if_contains("xiaozhi_session");
            xiaozhi_session && xiaozhi_session->is_object()) {
            return xiaozhi_session->as_object();
        }
    }

    if (auto *xiaozhi_session = root.if_contains("xiaozhi_session");
        xiaozhi_session && xiaozhi_session->is_object()) {
        return xiaozhi_session->as_object();
    }

    if (auto *xiaozhi = root.if_contains("xiaozhi");
        xiaozhi && xiaozhi->is_object()) {
        return xiaozhi->as_object();
    }

    return {};
}

void log_unsupported_client_operation(char const *operation,
                                      std::string const &payload)
{
    LOG(WARNING) << "[小智] 当前 WebSocket 协议未定义客户端 " << operation
                 << " 事件，已忽略"
                 << (payload.empty() ? "" : ": ") << payload;
    std::cout << "[小智] 当前 WebSocket 协议未定义客户端 " << operation
              << " 事件，已忽略" << std::endl;
}
} // namespace

XiaozhiSession::XiaozhiSession(
    boost::json::value &connection_config,
    voice_dialog::VoiceDialogSessionOptions options)
    : config_(connection_config)
    , transport_(connection_config)
    , options_(std::move(options))
{
    init_opus_encoder();
    init_opus_decoder(configured_tts_sample_rate(), 1);
    transport_.set_text_message_handler([this](std::string message) {
        handle_text_message(std::move(message));
    });
    transport_.set_binary_message_handler([this](std::vector<uint8_t> payload) {
        handle_binary_message(std::move(payload));
    });
}

XiaozhiSession::~XiaozhiSession()
{
    if (opus_encoder_) {
        opus_encoder_destroy(opus_encoder_);
        opus_encoder_ = nullptr;
    }
    if (opus_decoder_) {
        opus_decoder_destroy(opus_decoder_);
        opus_decoder_ = nullptr;
    }
}

void XiaozhiSession::run()
{
    transport_.run();
}

void XiaozhiSession::stop()
{
    transport_.stop();
}

std::string XiaozhiSession::usage_report() const
{
    return usage_report_;
}

void XiaozhiSession::begin_backend_connection()
{
    if (hello_sent_) {
        LOG(INFO) << "[小智] hello 已发送，忽略重复发送";
        return;
    }

    auto event = make_hello_event();
    std::string message = boost::json::serialize(event);
    LOG(INFO) << "[小智] 发送 hello" << std::endl << message;
    std::cout << "[小智] 发送 hello" << std::endl
              << message << std::endl;
    transport_.write_json(event);
    hello_sent_ = true;
}

void XiaozhiSession::end_backend_connection()
{
    LOG(INFO) << "[小智] 后端连接结束";
    std::cout << "[小智] 后端连接结束" << std::endl;
}

void XiaozhiSession::begin_conversation(
    boost::json::value &session_config,
    std::function<void()> on_user_barge_in)
{
    on_user_barge_in_ = std::move(on_user_barge_in);

    if (session_config.is_object()) {
        auto const &root = session_config.as_object();
        if (auto *xiaozhi_session = root.if_contains("xiaozhi_session");
            xiaozhi_session && xiaozhi_session->is_object()) {
            auto const &obj = xiaozhi_session->as_object();
            session_id_ = string_field(obj, "session_id", session_id_);
            listen_mode_ = string_field(obj, "listen_mode", listen_mode_);
        }
    }

    conversation_requested_ = true;
    send_start_listen_if_ready();

    if (!options_.hello_text.empty()) {
        send_greeting(options_.hello_text);
    }
}

void XiaozhiSession::end_conversation()
{
    if (!listen_started_) {
        conversation_requested_ = false;
        LOG(INFO) << "[小智] 尚未开始监听，忽略 listen stop";
        return;
    }

    auto event = make_listen_event("stop");
    LOG(INFO) << "[小智] 发送 listen stop" << std::endl
              << boost::json::serialize(event);
    std::cout << "[小智] 停止监听" << std::endl;
    transport_.write_json(event);
    listen_started_ = false;
    conversation_requested_ = false;
    pcm_encode_buffer_.clear();
}

void XiaozhiSession::send_greeting(std::string text)
{
    log_unsupported_client_operation("send_greeting", text);
}

void XiaozhiSession::send_microphone_frame(int16_t *pcm, size_t sample_count)
{
    if (!listen_started_)
        return;
    if (!opus_encoder_ || !pcm || sample_count == 0)
        return;

    uploaded_audio_frames_++;

    pcm_encode_buffer_.insert(pcm_encode_buffer_.end(), pcm,
                              pcm + sample_count);
    while (pcm_encode_buffer_.size() >=
           static_cast<size_t>(opus_frame_samples_)) {
        std::vector<uint8_t> packet(kMaxOpusPacketBytes);
        int encoded_bytes =
            opus_encode(opus_encoder_, pcm_encode_buffer_.data(),
                        opus_frame_samples_, packet.data(),
                        static_cast<int>(packet.size()));
        if (encoded_bytes < 0) {
            LOG(ERROR) << "[小智] OPUS 编码失败: "
                       << opus_strerror(encoded_bytes);
            pcm_encode_buffer_.erase(
                pcm_encode_buffer_.begin(),
                pcm_encode_buffer_.begin() + opus_frame_samples_);
            continue;
        }

        packet.resize(static_cast<size_t>(encoded_bytes));
        uploaded_opus_frames_++;
        if (uploaded_opus_frames_ % 50 == 1) {
            LOG(INFO) << "[小智] 上传 OPUS 音频帧: "
                      << uploaded_opus_frames_
                      << " 字节数: " << packet.size();
        }
        transport_.write_binary(std::move(packet));
        pcm_encode_buffer_.erase(
            pcm_encode_buffer_.begin(),
            pcm_encode_buffer_.begin() + opus_frame_samples_);
    }
}

void XiaozhiSession::push_tts_text(bool first_chunk, bool last_chunk,
                                   std::string text)
{
    (void)first_chunk;
    (void)last_chunk;
    log_unsupported_client_operation("push_tts_text", text);
}

void XiaozhiSession::push_text_query(std::string text)
{
    log_unsupported_client_operation("push_text_query", text);
}

void XiaozhiSession::push_external_context(std::string context_text)
{
    log_unsupported_client_operation("push_external_context", context_text);
}

void XiaozhiSession::notify_drop_current_tts_sentence()
{
    auto event = make_abort_event("user_interrupted");
    LOG(INFO) << "[小智] 发送 abort" << std::endl
              << boost::json::serialize(event);
    std::cout << "[小智] 中止当前回复" << std::endl;
    transport_.write_json(event);
}

void XiaozhiSession::notify_wake_word_detected(std::string keyword)
{
    auto event = make_abort_event("wake_word_detected");
    LOG(INFO) << "[小智] 发送 abort" << std::endl
              << boost::json::serialize(event);
    std::cout << "[小智] 唤醒词触发"
              << (keyword.empty() ? "" : ": ") << keyword << std::endl;
    transport_.write_json(event);
}

void XiaozhiSession::init_opus_encoder()
{
    auto cfg = xiaozhi_session_config(config_);
    auto audio_cfg = object_field(cfg, "audio_params");
    opus_sample_rate_ = int_field(audio_cfg, "sample_rate", 16000);
    opus_channels_ = int_field(audio_cfg, "channels", 1);
    opus_frame_duration_ms_ = int_field(audio_cfg, "frame_duration", 60);
    opus_frame_samples_ = opus_sample_rate_ * opus_frame_duration_ms_ / 1000;

    if (opus_sample_rate_ != kPublicPcmSampleRate ||
        opus_channels_ != kPublicPcmChannels) {
        LOG(WARNING) << "[小智] 公共麦克风 PCM 固定为 16kHz mono，当前 "
                        "xiaozhi_session.audio_params 为 "
                     << opus_sample_rate_ << "Hz/" << opus_channels_
                     << "ch，请确认配置与公共音频层一致";
    }

    int error = OPUS_OK;
    opus_encoder_ =
        opus_encoder_create(opus_sample_rate_, opus_channels_,
                            OPUS_APPLICATION_VOIP, &error);
    if (error != OPUS_OK || !opus_encoder_) {
        throw std::runtime_error(std::string("failed to create OPUS encoder: ") +
                                 opus_strerror(error));
    }

    opus_encoder_ctl(opus_encoder_, OPUS_SET_SIGNAL(OPUS_SIGNAL_VOICE));
    opus_encoder_ctl(opus_encoder_, OPUS_SET_BITRATE(OPUS_AUTO));
    opus_encoder_ctl(opus_encoder_, OPUS_SET_COMPLEXITY(5));

    LOG(INFO) << "[小智] OPUS 编码器初始化完成: " << opus_sample_rate_
              << "Hz, channels=" << opus_channels_
              << ", frame_duration_ms=" << opus_frame_duration_ms_
              << ", frame_samples=" << opus_frame_samples_;
}

int XiaozhiSession::configured_tts_sample_rate() const
{
    if (!config_.is_object())
        return 24000;
    auto const &root = config_.as_object();
    auto *session = root.if_contains("session");
    if (!session || !session->is_object())
        return 24000;
    auto *tts = session->as_object().if_contains("tts");
    if (!tts || !tts->is_object())
        return 24000;
    auto *audio = tts->as_object().if_contains("audio_config");
    if (!audio || !audio->is_object())
        return 24000;
    return int_field(audio->as_object(), "sample_rate", 24000);
}

void XiaozhiSession::init_opus_decoder(int sample_rate, int channels)
{
    if (sample_rate <= 0)
        sample_rate = 24000;
    if (channels <= 0)
        channels = 1;

    if (opus_decoder_) {
        opus_decoder_destroy(opus_decoder_);
        opus_decoder_ = nullptr;
    }

    int error = OPUS_OK;
    opus_decoder_ = opus_decoder_create(sample_rate, channels, &error);
    if (error != OPUS_OK || !opus_decoder_) {
        throw std::runtime_error(std::string("failed to create OPUS decoder: ") +
                                 opus_strerror(error));
    }

    opus_decode_sample_rate_ = sample_rate;
    opus_decode_channels_ = channels;
    opus_decode_max_frame_samples_ = sample_rate * 120 / 1000;

    LOG(INFO) << "[小智] OPUS 解码器初始化完成: "
              << opus_decode_sample_rate_
              << "Hz, channels=" << opus_decode_channels_
              << ", max_frame_samples=" << opus_decode_max_frame_samples_;
}

boost::json::object XiaozhiSession::make_hello_event() const
{
    auto cfg = xiaozhi_session_config(config_);
    auto audio_cfg = object_field(cfg, "audio_params");
    auto features_cfg = object_field(cfg, "features");

    boost::json::object features;
    features["mcp"] = bool_field(features_cfg, "mcp", true);

    boost::json::object audio_params;
    audio_params["format"] = string_field(audio_cfg, "format", "opus");
    audio_params["sample_rate"] = int_field(audio_cfg, "sample_rate", 16000);
    audio_params["channels"] = int_field(audio_cfg, "channels", 1);
    audio_params["frame_duration"] =
        int_field(audio_cfg, "frame_duration", 60);

    boost::json::object event;
    event["type"] = "hello";
    event["version"] = int_field(cfg, "version", 1);
    event["transport"] = string_field(cfg, "transport", "websocket");
    event["features"] = std::move(features);
    event["audio_params"] = std::move(audio_params);
    return event;
}

void XiaozhiSession::send_start_listen_if_ready()
{
    if (!conversation_requested_ || !hello_confirmed_ || listen_started_) {
        if (conversation_requested_ && !hello_confirmed_) {
            LOG(INFO) << "[小智] 等待服务端 hello 后再发送 listen start";
        }
        return;
    }

    if (should_wait_for_mcp_initialize()) {
        LOG(INFO) << "[小智] 等待 MCP initialize 后再发送 listen start";
        return;
    }

    auto event = make_listen_event("start", listen_mode_);
    LOG(INFO) << "[小智] 发送 listen start" << std::endl
              << boost::json::serialize(event);
    std::cout << "[小智] 开始监听，模式: " << listen_mode_ << std::endl;
    transport_.write_json(event);
    listen_started_ = true;
    pcm_encode_buffer_.clear();
}

void XiaozhiSession::send_mcp_tools_if_ready(boost::json::value id, bool force)
{
    if (!force && mcp_tools_sent_)
        return;

    boost::json::array tools;
    for (auto const &tool : options_.mcp_tools) {
        if (tool.name.empty())
            continue;

        boost::json::object item;
        item["name"] = tool.name;
        item["description"] = tool.description;
        if (tool.input_schema.is_null()) {
            boost::json::object schema;
            schema["type"] = "object";
            boost::json::object properties;
            schema["properties"] = std::move(properties);
            item["inputSchema"] = std::move(schema);
        } else {
            item["inputSchema"] = tool.input_schema;
        }
        tools.emplace_back(std::move(item));
    }

    if (tools.empty() && !force)
        return;

    boost::json::object result;
    result["tools"] = std::move(tools);

    boost::json::object payload;
    payload["jsonrpc"] = "2.0";
    payload["id"] = std::move(id);
    payload["result"] = std::move(result);

    boost::json::object event;
    event["session_id"] = session_id_;
    event["type"] = "mcp";
    event["payload"] = std::move(payload);

    LOG(INFO) << "[小智] 发送 MCP tools 列表" << std::endl
              << boost::json::serialize(event);
    std::cout << "[小智] 发送 MCP tools 列表，数量: "
              << options_.mcp_tools.size() << std::endl;
    transport_.write_json(event);
    mcp_tools_sent_ = true;
}

bool XiaozhiSession::should_wait_for_mcp_initialize() const
{
    if (mcp_initialized_ || options_.mcp_tools.empty())
        return false;

    auto cfg = xiaozhi_session_config(config_);
    auto features_cfg = object_field(cfg, "features");
    return bool_field(features_cfg, "mcp", true);
}

boost::json::object XiaozhiSession::make_listen_event(std::string state,
                                                      std::string mode) const
{
    boost::json::object event;
    event["session_id"] = session_id_;
    event["type"] = "listen";
    event["state"] = std::move(state);
    if (!mode.empty())
        event["mode"] = std::move(mode);
    return event;
}

boost::json::object XiaozhiSession::make_abort_event(std::string reason) const
{
    boost::json::object event;
    event["session_id"] = session_id_;
    event["type"] = "abort";
    if (!reason.empty())
        event["reason"] = std::move(reason);
    return event;
}

void XiaozhiSession::handle_text_message(std::string message)
{
    try {
        boost::json::value value = boost::json::parse(message);
        if (!value.is_object())
            return;

        auto const &obj = value.as_object();
        std::string type = string_field(obj, "type");
        LOG(INFO) << std::endl
                  << "[小智收到文本消息] 类型: "
                  << (type.empty() ? "未知" : type);
        LOG(INFO) << std::endl << message;

        if (type == "hello") {
            hello_confirmed_ = true;
            auto audio_params = object_field(obj, "audio_params");
            if (!audio_params.empty()) {
                LOG(INFO) << "[小智] 服务端音频参数: "
                          << boost::json::serialize(audio_params);
                int server_sample_rate =
                    int_field(audio_params, "sample_rate",
                              opus_decode_sample_rate_);
                int server_channels =
                    int_field(audio_params, "channels", opus_decode_channels_);
                if (server_channels != opus_decode_channels_) {
                    init_opus_decoder(opus_decode_sample_rate_,
                                      server_channels);
                }
                if (server_sample_rate != opus_decode_sample_rate_) {
                    LOG(WARNING)
                        << "[小智] 服务端 TTS sample_rate="
                        << server_sample_rate
                        << "，当前播放配置 sample_rate="
                        << opus_decode_sample_rate_
                        << "；将继续解码为播放配置的 PCM 采样率";
                }
            }
            std::cout << "[小智] hello 已确认" << std::endl;
            send_start_listen_if_ready();
            return;
        }

        if (type == "tts") {
            std::string state = string_field(obj, "state");
            std::string text = string_field(obj, "text");
            LOG(INFO) << "[小智] TTS 状态: " << state;
            if (state == "start") {
                std::cout << "[小智] TTS 开始" << std::endl;
            } else if (state == "stop") {
                std::cout << "[小智] TTS 停止" << std::endl;
            } else if (state == "sentence_start") {
                LOG(INFO) << std::endl
                          << "[模型回复]" << std::endl
                          << text << std::endl;
                std::cout << "\n[模型回复]" << std::endl
                          << text << std::endl;
                if (!text.empty() && options_.on_model_response)
                    options_.on_model_response(text);
            }
            return;
        }

        if (type == "llm") {
            std::string emotion = string_field(obj, "emotion");
            LOG(INFO) << "[小智] 情感状态: " << emotion;
            return;
        }

        if (type == "mcp") {
            auto payload = object_field(obj, "payload");
            if (!payload.empty())
                handle_mcp_message(payload);
            return;
        }

        if (type == "error") {
            LOG(ERROR) << "小智实时语音错误: " << message;
            std::cout << "[小智实时语音错误]" << std::endl
                      << message << std::endl;
        }
    } catch (std::exception const &e) {
        LOG(ERROR) << "小智实时语音文本消息解析失败: " << e.what()
                   << " raw=" << message;
    }
}

void XiaozhiSession::handle_mcp_message(boost::json::object const &payload)
{
    std::string method = string_field(payload, "method");
    boost::json::value id;
    if (auto *id_value = payload.if_contains("id"))
        id = *id_value;
    if (method == "initialize") {
        handle_mcp_initialize(std::move(id), object_field(payload, "params"));
        return;
    }

    if (method == "tools/list") {
        send_mcp_tools_if_ready(std::move(id), true);
        return;
    }

    if (method != "tools/call") {
        LOG(INFO) << "[小智] 忽略非 tools/call MCP 消息: " << method;
        return;
    }

    auto params = object_field(payload, "params");
    std::string name = string_field(params, "name");
    auto arguments = object_field(params, "arguments");

    if (name.empty()) {
        send_mcp_error(std::move(id), -32602,
                       "MCP tools/call missing params.name");
        return;
    }

    auto it = std::find_if(
        options_.mcp_tools.begin(), options_.mcp_tools.end(),
        [&name](voice_dialog::VoiceDialogMcpTool const &tool) {
            return tool.name == name;
        });
    if (it == options_.mcp_tools.end() || !it->handler) {
        send_mcp_error(std::move(id), -32601,
                       "MCP tool not found: " + name);
        return;
    }

    try {
        LOG(INFO) << "[小智] 调用 MCP tool: " << name;
        auto result = it->handler(make_tool_arguments(arguments));
        send_mcp_result(std::move(id), std::move(result));
    } catch (std::exception const &e) {
        send_mcp_error(std::move(id), -32000,
                       "MCP tool failed: " + std::string(e.what()));
    }
}

void XiaozhiSession::handle_mcp_initialize(
    boost::json::value id, boost::json::object const &params)
{
    runtime_capabilities_.clear();
    auto capabilities = object_field(params, "capabilities");
    if (!capabilities.empty()) {
        runtime_capabilities_ = capabilities;
        if (auto *vision = runtime_capabilities_.if_contains("vision");
            vision && vision->is_object()) {
            auto const &vision_obj = vision->as_object();
            LOG(INFO) << "[小智] 收到 vision capability: "
                      << boost::json::serialize(*vision);
            std::cout << "[小智] 收到 vision capability: "
                      << string_field(vision_obj, "url") << std::endl;
        }
    }
    if (!transport_.device_id().empty())
        runtime_capabilities_["device_id"] = transport_.device_id();
    if (!transport_.client_id().empty())
        runtime_capabilities_["client_id"] = transport_.client_id();

    boost::json::object server_info;
    server_info["name"] = "awsome_doubao2";
    server_info["version"] = "1.0.0";

    boost::json::object capabilities_result;
    boost::json::object tools;
    capabilities_result["tools"] = std::move(tools);

    boost::json::object result;
    result["protocolVersion"] = "2024-11-05";
    result["capabilities"] = std::move(capabilities_result);
    result["serverInfo"] = std::move(server_info);

    send_mcp_result(std::move(id), std::move(result));
    mcp_initialized_ = true;
    send_mcp_tools_if_ready(boost::json::value(2));
    send_start_listen_if_ready();
}

boost::json::object XiaozhiSession::make_tool_arguments(
    boost::json::object const &arguments) const
{
    boost::json::object merged = arguments;
    if (!runtime_capabilities_.empty()) {
        boost::json::object runtime;
        runtime["capabilities"] = runtime_capabilities_;
        merged["_runtime"] = std::move(runtime);
    }
    return merged;
}

void XiaozhiSession::send_mcp_result(boost::json::value id,
                                     boost::json::value result)
{
    boost::json::object payload;
    payload["jsonrpc"] = "2.0";
    payload["id"] = std::move(id);
    payload["result"] = std::move(result);

    boost::json::object event;
    event["session_id"] = session_id_;
    event["type"] = "mcp";
    event["payload"] = std::move(payload);

    LOG(INFO) << "[小智] MCP tool 调用成功" << std::endl
              << boost::json::serialize(event);
    transport_.write_json(event);
}

void XiaozhiSession::send_mcp_error(boost::json::value id, int code,
                                    std::string message)
{
    boost::json::object error;
    error["code"] = code;
    error["message"] = std::move(message);

    boost::json::object payload;
    payload["jsonrpc"] = "2.0";
    payload["id"] = std::move(id);
    payload["error"] = std::move(error);

    boost::json::object event;
    event["session_id"] = session_id_;
    event["type"] = "mcp";
    event["payload"] = std::move(payload);

    LOG(WARNING) << "[小智] MCP tool 调用失败" << std::endl
                 << boost::json::serialize(event);
    transport_.write_json(event);
}

void XiaozhiSession::handle_binary_message(std::vector<uint8_t> payload)
{
    if (!opus_decoder_ || payload.empty())
        return;

    received_binary_frames_++;
    if (received_binary_frames_ % 50 == 1) {
        LOG(INFO) << "[小智] 收到 OPUS TTS 二进制帧，字节数: "
                  << payload.size();
    }

    std::vector<int16_t> pcm(static_cast<size_t>(
        opus_decode_max_frame_samples_ * opus_decode_channels_));
    int decoded_samples =
        opus_decode(opus_decoder_, payload.data(),
                    static_cast<int>(payload.size()), pcm.data(),
                    opus_decode_max_frame_samples_, 0);
    if (decoded_samples < 0) {
        LOG(ERROR) << "[小智] OPUS 解码失败: "
                   << opus_strerror(decoded_samples);
        return;
    }

    size_t sample_count =
        static_cast<size_t>(decoded_samples * opus_decode_channels_);
    size_t byte_count = sample_count * sizeof(int16_t);
    std::vector<uint8_t> pcm_bytes(byte_count);
    std::memcpy(pcm_bytes.data(), pcm.data(), byte_count);

    if (received_binary_frames_ % 50 == 1) {
        LOG(INFO) << "[小智] OPUS TTS 已解码为 PCM，采样点数: "
                  << sample_count << " 字节数: " << byte_count;
    }
    if (options_.on_tts_audio)
        options_.on_tts_audio(std::move(pcm_bytes));
}

} // namespace konodoki
