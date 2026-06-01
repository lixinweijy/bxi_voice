#include "XiaozhiBackendAdapter.hpp"

#include "XiaozhiMcpCodec.hpp"
#include "XiaozhiOpusCodec.hpp"
#include "XiaozhiProtocolCodec.hpp"
#include "XiaozhiSessionState.hpp"
#include "backends/xiaozhi/xiaozhi_config.hpp"

#include <algorithm>
#include <memory>
#include <ng-log/logging.h>
#include <stdexcept>
#include <utility>

namespace konodoki
{

namespace
{
void log_unsupported_client_operation(char const *operation,
                                      std::string const &payload)
{
    LOG(WARNING) << "[小智] 当前 WebSocket 协议未定义客户端 " << operation
                 << " 事件，已忽略"
                 << (payload.empty() ? "" : ": ") << payload;
}

} // namespace

XiaozhiBackendAdapter::XiaozhiBackendAdapter(
    XiaozhiBackendConnectionConfig config,
    XiaozhiTurnConfig turn_config,
    voice_dialog::VoiceBackendOptions options)
    : config_(std::move(config.protocol_config))
    , turn_config_(std::move(turn_config))
    , transport_(std::move(config.connection))
    , options_(std::move(options))
    , state_(std::make_unique<XiaozhiSessionState>())
    , opus_codec_(std::make_unique<XiaozhiOpusCodec>(config_))
{
    transport_.set_text_message_handler([this](std::string message) {
        handle_text_message(std::move(message));
    });
    transport_.set_binary_message_handler([this](std::vector<uint8_t> payload) {
        handle_binary_message(std::move(payload));
    });
    transport_.set_status_handler([this](std::string text) {
        emit_status(std::move(text));
    });
    transport_.set_wait_for_user_handler([this]() {
        if (options_.wait_for_user) {
            options_.wait_for_user();
        }
    });
}

XiaozhiBackendAdapter::~XiaozhiBackendAdapter() = default;

void XiaozhiBackendAdapter::run()
{
    transport_.run();
}

void XiaozhiBackendAdapter::stop()
{
    transport_.stop();
}

voice_dialog::BackendCapabilities XiaozhiBackendAdapter::capabilities() const
{
    using voice_dialog::BackendCapability;
    return BackendCapability::AudioInput |
           BackendCapability::CancelResponse | BackendCapability::WakeWord;
}

void XiaozhiBackendAdapter::connect()
{
    if (!state_->transport_connected) {
        emit_status("正在连接小智实时语音对话");
        transport_.connect();
        state_->transport_connected = true;
        emit_status("成功连接小智实时语音对话");
    }

    if (state_->hello_sent) {
        return;
    }

    auto event = make_xiaozhi_hello_event(config_);
    transport_.write_json(event);
    state_->hello_sent = true;
}

void XiaozhiBackendAdapter::disconnect()
{
    emit_status("[小智] 后端连接结束");
}

void XiaozhiBackendAdapter::start_turn()
{
    if (!turn_config_.session_id.empty()) {
        state_->session_id = turn_config_.session_id;
    }
    state_->listen_mode = turn_config_.listen_mode;

    state_->conversation_requested = true;
    send_start_listen_if_ready();

    if (!options_.hello_text.empty() &&
        voice_dialog::backend_has_capability(
            capabilities(), voice_dialog::BackendCapability::Greeting)) {
        send_greeting(options_.hello_text);
    }
}

void XiaozhiBackendAdapter::stop_turn()
{
    if (!state_->listen_started) {
        state_->conversation_requested = false;
        return;
    }

    auto event = make_xiaozhi_listen_event(state_->session_id, "stop");
    emit_status("[小智] 停止监听");
    transport_.write_json(event);
    state_->listen_started = false;
    state_->conversation_requested = false;
    opus_codec_->clear_encode_buffer();
}

void XiaozhiBackendAdapter::send_greeting(std::string text)
{
    log_unsupported_client_operation("send_greeting", text);
}

void XiaozhiBackendAdapter::send_audio(int16_t *pcm, size_t sample_count)
{
    if (!state_->listen_started)
        return;
    if (!pcm || sample_count == 0)
        return;

    state_->uploaded_audio_frames++;
    auto packets = opus_codec_->encode_pcm(pcm, sample_count);
    for (auto &packet : packets) {
        state_->uploaded_opus_frames++;
        transport_.write_binary(std::move(packet));
    }
}

void XiaozhiBackendAdapter::send_tts_text(bool first_chunk, bool last_chunk,
                                   std::string text)
{
    (void)first_chunk;
    (void)last_chunk;
    log_unsupported_client_operation("send_tts_text", text);
}

void XiaozhiBackendAdapter::send_text(std::string text)
{
    log_unsupported_client_operation("send_text", text);
}

void XiaozhiBackendAdapter::send_external_context(std::string context_text)
{
    log_unsupported_client_operation("send_external_context", context_text);
}

void XiaozhiBackendAdapter::cancel_response()
{
    auto event = make_xiaozhi_abort_event(state_->session_id,
                                          "user_interrupted");
    emit_status("[小智] 中止当前回复");
    transport_.write_json(event);
}

void XiaozhiBackendAdapter::wake_word(std::string keyword)
{
    auto event = make_xiaozhi_abort_event(state_->session_id,
                                          "wake_word_detected");
    emit_status("[小智] 唤醒词触发" +
                (keyword.empty() ? std::string{} : ": " + keyword));
    transport_.write_json(event);
}

void XiaozhiBackendAdapter::send_start_listen_if_ready()
{
    if (!state_->conversation_requested || !state_->hello_confirmed ||
        state_->listen_started) {
        return;
    }

    if (should_wait_for_mcp_initialize()) {
        return;
    }

    auto event = make_xiaozhi_listen_event(state_->session_id, "start",
                                           state_->listen_mode);
    emit_status("[小智] 开始监听，模式: " + state_->listen_mode);
    transport_.write_json(event);
    state_->listen_started = true;
    opus_codec_->clear_encode_buffer();
}

void XiaozhiBackendAdapter::send_mcp_tools_if_ready(nlohmann::json id, bool force)
{
    if (!force && state_->mcp_tools_sent)
        return;

    if (options_.mcp_tools.empty() && !force)
        return;

    transport_.write_json(make_xiaozhi_mcp_tools_result_event(
        state_->session_id, std::move(id), options_.mcp_tools));
    state_->mcp_tools_sent = true;
}

bool XiaozhiBackendAdapter::should_wait_for_mcp_initialize() const
{
    if (state_->mcp_initialized || options_.mcp_tools.empty())
        return false;

    return config_.features_mcp;
}

void XiaozhiBackendAdapter::handle_text_message(std::string message)
{
    try {
        auto event = decode_xiaozhi_text_event(message);
        switch (event.type) {
        case XiaozhiTextEventType::Ignored:
            return;
        case XiaozhiTextEventType::Hello:
            state_->hello_confirmed = true;
            if (event.has_audio_params) {
                opus_codec_->configure_server_audio(event.sample_rate,
                                                    event.channels);
            }
            emit_status("[小智] hello 已确认");
            send_start_listen_if_ready();
            return;
        case XiaozhiTextEventType::TtsStart:
            emit_status("[小智] TTS 开始");
            return;
        case XiaozhiTextEventType::TtsStop:
            emit_status("[小智] TTS 停止");
            return;
        case XiaozhiTextEventType::TtsSentenceStart:
            emit_status("[小智] 模型回复: " + event.text);
            if (!event.text.empty() && options_.on_event)
                options_.on_event(
                    voice_dialog::BackendEvent::model_response(event.text));
            return;
        case XiaozhiTextEventType::Mcp:
            if (!event.payload.empty())
                handle_mcp_message(event.payload);
            return;
        case XiaozhiTextEventType::Error:
            LOG(ERROR) << "小智实时语音错误: " << event.text;
            if (options_.on_event) {
                options_.on_event(voice_dialog::BackendEvent::error(
                    "小智实时语音错误: " + event.text));
            }
            return;
        }
    } catch (std::exception const &e) {
        LOG(ERROR) << "小智实时语音文本消息解析失败: " << e.what()
                   << " raw=" << message;
    }
}

void XiaozhiBackendAdapter::handle_mcp_message(nlohmann::json const &payload)
{
    auto request = decode_xiaozhi_mcp_request(payload);
    if (request.type == XiaozhiMcpRequestType::Initialize) {
        handle_mcp_initialize(std::move(request.id), request.params);
        return;
    }

    if (request.type == XiaozhiMcpRequestType::ToolsList) {
        send_mcp_tools_if_ready(std::move(request.id), true);
        return;
    }

    if (request.type != XiaozhiMcpRequestType::ToolsCall) {
        return;
    }

    if (request.tool_name.empty()) {
        transport_.write_json(make_xiaozhi_mcp_error_event(
            state_->session_id, std::move(request.id), -32602,
            "MCP tools/call missing params.name"));
        return;
    }

    auto it = std::find_if(
        options_.mcp_tools.begin(), options_.mcp_tools.end(),
        [&request](voice_dialog::VoiceDialogMcpTool const &tool) {
            return tool.name == request.tool_name;
        });
    if (it == options_.mcp_tools.end() || !it->handler) {
        transport_.write_json(make_xiaozhi_mcp_error_event(
            state_->session_id, std::move(request.id), -32601,
            "MCP tool not found: " + request.tool_name));
        return;
    }

    try {
        auto result = it->handler(make_xiaozhi_mcp_tool_arguments(
            request.tool_arguments, state_->runtime_capabilities));
        transport_.write_json(make_xiaozhi_mcp_result_event(
            state_->session_id, std::move(request.id), std::move(result)));
    } catch (std::exception const &e) {
        transport_.write_json(make_xiaozhi_mcp_error_event(
            state_->session_id, std::move(request.id), -32000,
            "MCP tool failed: " + std::string(e.what())));
    }
}

void XiaozhiBackendAdapter::handle_mcp_initialize(
    nlohmann::json id, nlohmann::json const &params)
{
    state_->runtime_capabilities.clear();
    auto capabilities = xiaozhi_mcp_capabilities(params);
    if (!capabilities.empty()) {
        state_->runtime_capabilities = capabilities;
        auto vision_url = xiaozhi_mcp_vision_url(
            state_->runtime_capabilities);
        if (!vision_url.empty()) {
            emit_status("[小智] 收到 vision capability: " + vision_url);
        }
    }
    if (!transport_.device_id().empty())
        state_->runtime_capabilities["device_id"] = transport_.device_id();
    if (!transport_.client_id().empty())
        state_->runtime_capabilities["client_id"] = transport_.client_id();

    transport_.write_json(make_xiaozhi_mcp_initialize_result_event(
        state_->session_id, std::move(id)));
    state_->mcp_initialized = true;
    send_mcp_tools_if_ready(nlohmann::json(2));
    send_start_listen_if_ready();
}

void XiaozhiBackendAdapter::handle_binary_message(std::vector<uint8_t> payload)
{
    if (payload.empty())
        return;

    state_->received_binary_frames++;
    auto pcm_bytes = opus_codec_->decode_to_pcm_bytes(payload);
    if (pcm_bytes.empty())
        return;

    if (options_.on_event)
        options_.on_event(
            voice_dialog::BackendEvent::tts_audio(std::move(pcm_bytes)));
}

void XiaozhiBackendAdapter::emit_status(std::string text) const
{
    if (options_.on_event) {
        options_.on_event(voice_dialog::BackendEvent::status(std::move(text)));
    }
}

} // namespace konodoki
