#include "BaiduBackendAdapter.hpp"

#include "BaiduProtocolCodec.hpp"
#include "BaiduSessionState.hpp"
#include "backends/baidu/baidu_config.hpp"

#include <exception>
#include <memory>
#include <ng-log/logging.h>
#include <utility>

namespace konodoki
{

namespace
{
void log_unsupported_client_operation(char const *operation,
                                      std::string const &payload)
{
    LOG(WARNING) << "[百度] 当前实时语音文档未定义客户端 " << operation
                 << " 事件，已忽略"
                 << (payload.empty() ? "" : ": ") << payload;
}

} // namespace

BaiduBackendAdapter::BaiduBackendAdapter(BaiduConnectionConfig config,
                           BaiduTurnConfig turn_config,
                           voice_dialog::VoiceBackendOptions options)
    : transport_(std::move(config))
    , turn_config_(std::move(turn_config))
    , options_(std::move(options))
    , state_(std::make_unique<BaiduSessionState>())
{
    transport_.set_message_handler(
        [this](std::string message) { handle_message(std::move(message)); });
}

BaiduBackendAdapter::~BaiduBackendAdapter() = default;

void BaiduBackendAdapter::run()
{
    transport_.run();
}

void BaiduBackendAdapter::stop()
{
    transport_.stop();
}

voice_dialog::BackendCapabilities BaiduBackendAdapter::capabilities() const
{
    return voice_dialog::backend_capability(
        voice_dialog::BackendCapability::AudioInput);
}

void BaiduBackendAdapter::connect()
{
    emit_status("正在连接百度实时语音对话");
    transport_.connect();
    emit_status("[百度] 后端连接已建立");
}

void BaiduBackendAdapter::disconnect()
{
    emit_status("[百度] 后端连接结束");
}

void BaiduBackendAdapter::start_turn()
{
    state_->reset_turn();

    emit_status("[百度] 会话配置已发送");
    transport_.write_json(make_baidu_session_update_event(turn_config_));
    if (!options_.hello_text.empty() &&
        voice_dialog::backend_has_capability(
            capabilities(), voice_dialog::BackendCapability::Greeting)) {
        send_greeting(options_.hello_text);
    }
}

void BaiduBackendAdapter::stop_turn()
{
    log_unsupported_client_operation("stop_turn/response.cancel", {});
}

void BaiduBackendAdapter::send_greeting(std::string text)
{
    log_unsupported_client_operation("send_greeting", text);
}

void BaiduBackendAdapter::send_audio(int16_t *pcm, size_t sample_count)
{
    state_->uploaded_audio_frames++;
    transport_.write_json(make_baidu_audio_append_event(pcm, sample_count));
}

void BaiduBackendAdapter::send_tts_text(bool first_chunk, bool last_chunk,
                                 std::string text)
{
    (void)first_chunk;
    (void)last_chunk;
    log_unsupported_client_operation("send_tts_text", text);
}

void BaiduBackendAdapter::send_text(std::string text)
{
    log_unsupported_client_operation("send_text", text);
}

void BaiduBackendAdapter::send_external_context(std::string context_text)
{
    log_unsupported_client_operation("send_external_context", context_text);
}

void BaiduBackendAdapter::cancel_response()
{
    log_unsupported_client_operation("cancel_response/"
                                     "response.cancel",
                                     {});
}

void BaiduBackendAdapter::wake_word(std::string keyword)
{
    log_unsupported_client_operation("wake_word", keyword);
}

void BaiduBackendAdapter::handle_message(std::string message)
{
    try {
        auto event = decode_baidu_event(message);
        switch (event.type) {
        case BaiduEventType::Ignored:
            return;
        case BaiduEventType::SpeechStarted:
            emit_status("[用户开始说话]");
            if (options_.on_event)
                options_.on_event(voice_dialog::BackendEvent::user_barge_in());
            return;
        case BaiduEventType::SpeechStopped:
            emit_status("[用户停止说话]");
            return;
        case BaiduEventType::TranscriptionCompleted:
            if (!event.text.empty()) {
                emit_status("[用户问题] " + event.text);
            }
            if (!event.text.empty() && options_.on_event)
                options_.on_event(
                    voice_dialog::BackendEvent::user_speech_end(event.text));
            return;
        case BaiduEventType::AudioDelta:
            if (!event.audio.empty()) {
                if (options_.on_event)
                    options_.on_event(
                        voice_dialog::BackendEvent::tts_audio(
                            std::move(event.audio)));
            }
            return;
        case BaiduEventType::AudioDone:
            emit_status("[合成音频分句结束]");
            return;
        case BaiduEventType::ResponseTextDelta:
            state_->response_text_buffer += event.text;
            return;
        case BaiduEventType::ResponseTextDone: {
            std::string text = std::move(event.text);
            if (text.empty()) {
                text = state_->response_text_buffer;
            }
            state_->response_text_buffer.clear();
            if (!text.empty()) {
                state_->last_response_text = text;
                state_->response_text_delivered = true;
                emit_status("[模型回复] " + text);
            }
            if (!text.empty() && options_.on_event)
                options_.on_event(
                    voice_dialog::BackendEvent::model_response(text));
            return;
        }
        case BaiduEventType::ResponseDone:
            if (!state_->response_text_buffer.empty() &&
                !state_->response_text_delivered) {
                state_->last_response_text = state_->response_text_buffer;
                emit_status("[模型回复] " + state_->response_text_buffer);
                if (options_.on_event)
                    options_.on_event(
                        voice_dialog::BackendEvent::model_response(
                            state_->response_text_buffer));
            }
            state_->response_text_buffer.clear();
            state_->response_text_delivered = false;
            if (!event.usage_json.empty()) {
                state_->usage_report = std::move(event.usage_json);
                emit_status("[消耗统计] " + state_->usage_report);
            }
            return;
        case BaiduEventType::Error:
            LOG(ERROR) << "百度实时语音错误: " << event.text;
            if (options_.on_event) {
                options_.on_event(voice_dialog::BackendEvent::error(
                    "百度实时语音错误: " + event.text));
            }
            return;
        }
    } catch (std::exception const &e) {
        LOG(ERROR) << "百度实时语音事件解析失败: " << e.what()
                   << " raw=" << message;
    }
}

void BaiduBackendAdapter::emit_status(std::string text) const
{
    if (options_.on_event) {
        options_.on_event(voice_dialog::BackendEvent::status(std::move(text)));
    }
}

} // namespace konodoki
