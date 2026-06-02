#include "DoubaoBackendAdapter.hpp"

#include "DoubaoSessionState.hpp"

#include <memory>
#include <mutex>
#include <ng-log/logging.h>
#include <thread>
#include <utility>

namespace konodoki
{

namespace
{
constexpr size_t kMaxReconnectCachedAudioSamples = 16000 * 30;
}

DoubaoBackendAdapter::DoubaoBackendAdapter(DoubaoConfig config,
                                           DoubaoTurnConfig turn_config,
                                           DoubaoBackendAdapterOptions opts)
    : config_(std::move(config))
    , turn_config_(std::move(turn_config))
    , transport_(config_.websocket)
    , state_(std::make_unique<DoubaoSessionState>(
          kMaxReconnectCachedAudioSamples))
    , event_handler_(std::move(opts.on_event))
    , hello_text_(std::move(opts.hello_text))
{
    transport_.set_packet_handler([this](DoubaoBinaryPacket p) {
        handle_incoming_packet(std::move(p));
    });
}

DoubaoBackendAdapter::~DoubaoBackendAdapter()
{
    join_reconnect_thread();
}

void DoubaoBackendAdapter::run()
{
    transport_.run();
}

void DoubaoBackendAdapter::stop()
{
    join_reconnect_thread();
    transport_.stop();
}

voice_dialog::BackendCapabilities DoubaoBackendAdapter::capabilities() const
{
    using voice_dialog::BackendCapability;
    return BackendCapability::AudioInput | BackendCapability::Greeting |
           BackendCapability::TtsTextInput | BackendCapability::TextInput |
           BackendCapability::ExternalContext |
           BackendCapability::CancelResponse | BackendCapability::WakeWord;
}

void DoubaoBackendAdapter::connect()
{
    if (!transport_.is_connected()) {
        emit_status("[BXI] 正在连接实时语音 WebSocket");
        transport_.connect();
        emit_status("[BXI] WebSocket 连接已建立");
    }
    start_connection();
}

void DoubaoBackendAdapter::disconnect()
{
    finish_connection();
}

void DoubaoBackendAdapter::start_turn()
{
    start_session(turn_config_);
}

void DoubaoBackendAdapter::stop_turn()
{
    finish_session();
}

void DoubaoBackendAdapter::send_greeting(std::string text)
{
    send_hello(std::move(text));
}

void DoubaoBackendAdapter::send_audio(int16_t *pcm, size_t sample_count)
{
    if (state_->reconnecting_after_wake.load() ||
        transport_.is_reconnecting() ||
        !transport_.is_connected()) {
        cache_microphone_frame(pcm, sample_count);
        return;
    }

    send_task_audio(pcm, sample_count);
}

void DoubaoBackendAdapter::send_tts_text(bool first_chunk, bool last_chunk,
                                  std::string text)
{
    send_protocol_tts_text(first_chunk, last_chunk, std::move(text));
}

void DoubaoBackendAdapter::send_text(std::string text)
{
    send_text_query(std::move(text));
}

void DoubaoBackendAdapter::send_external_context(std::string context_text)
{
    send_protocol_external_context(std::move(context_text));
}

void DoubaoBackendAdapter::cancel_response()
{
    drop_current_tts_sentence();
}

void DoubaoBackendAdapter::wake_word(std::string keyword)
{
    if (!transport_.is_connected()) {
        bool expected = false;
        if (!state_->reconnecting_after_wake.compare_exchange_strong(
                expected, true)) {
            return;
        }

        std::lock_guard<std::mutex> lock(state_->reconnect_thread_mtx);
        if (state_->reconnect_thread.joinable()) {
            state_->reconnect_thread.join();
        }
        state_->reconnect_thread =
            std::thread([this, keyword = std::move(keyword)]() mutable {
                try {
                    bool const reconnected =
                        transport_.reconnect_if_disconnected();
                    if (reconnected) {
                        restart_connection_and_session();
                        flush_cached_microphone_frames();
                    }

                    if (transport_.is_connected()) {
                        send_text_query(std::move(keyword));
                    }
                } catch (std::exception const &e) {
                    LOG(ERROR) << "[BXI] 唤醒后重连恢复失败: " << e.what();
                }
                state_->reconnecting_after_wake.store(false);
            });
        return;
    }

    send_text_query(std::move(keyword));
}

void DoubaoBackendAdapter::cache_microphone_frame(int16_t *pcm, size_t sample_count)
{
    state_->cached_audio.push(pcm, sample_count);
}

void DoubaoBackendAdapter::flush_cached_microphone_frames()
{
    while (true) {
        auto frames = state_->cached_audio.drain();
        if (frames.empty()) {
            return;
        }

        for (auto &frame : frames) {
            if (!frame.empty()) {
                send_task_audio(frame.data(), frame.size());
            }
        }
    }
}

void DoubaoBackendAdapter::join_reconnect_thread()
{
    std::lock_guard<std::mutex> lock(state_->reconnect_thread_mtx);
    if (state_->reconnect_thread.joinable()) {
        state_->reconnect_thread.join();
    }
}

void DoubaoBackendAdapter::emit_status(std::string text) const
{
    if (event_handler_) {
        event_handler_(voice_dialog::BackendEvent::status(std::move(text)));
    }
}

} // namespace konodoki
