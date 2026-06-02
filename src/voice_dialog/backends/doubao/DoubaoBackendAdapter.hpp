#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>

#include "backends/doubao/doubao_config.hpp"
#include "doubao_protocol.hpp"
#include "doubao_ws_transport.hpp"
#include "VoiceBackend.hpp"
#include <string>

namespace konodoki
{

struct DoubaoSessionState;

/** 传入 DoubaoBackendAdapter 的会话侧回调与问候语（由后端工厂组装）。 */
struct DoubaoBackendAdapterOptions {
    voice_dialog::BackendEventHandler on_event{};
    std::string hello_text;
};

/** BXI协议栈上的 VoiceBackend 实现。 */
class DoubaoBackendAdapter : public voice_dialog::VoiceBackend {
public:
    DoubaoBackendAdapter(DoubaoConfig config, DoubaoTurnConfig turn_config,
                         DoubaoBackendAdapterOptions opts);
    ~DoubaoBackendAdapter() override;

    void run() override;
    void stop() override;

    voice_dialog::BackendCapabilities capabilities() const override;
    void connect() override;
    void disconnect() override;
    void start_turn() override;
    void stop_turn() override;
    void send_greeting(std::string text) override;
    void send_audio(int16_t *pcm, size_t sample_count) override;
    void send_tts_text(bool first_chunk, bool last_chunk,
                       std::string text) override;
    void send_text(std::string text) override;
    void send_external_context(std::string context_text) override;
    void cancel_response() override;
    void wake_word(std::string keyword) override;

private:
    void handle_incoming_packet(DoubaoBinaryPacket p);
    void dispatch_event(int event_id, const DoubaoBinaryPacket &p);

    void handle_error(const DoubaoBinaryPacket &p);
    void handle_session_started(const DoubaoBinaryPacket &p);
    void handle_session_finished(const DoubaoBinaryPacket &p);
    void handle_usage_response(const DoubaoBinaryPacket &p);
    void handle_tts_sentence_start(const DoubaoBinaryPacket &p);
    void handle_tts_sentence_end(const DoubaoBinaryPacket &p);
    void handle_tts_audio(const DoubaoBinaryPacket &p);
    void handle_asr_info(const DoubaoBinaryPacket &p);
    void handle_asr_response(const DoubaoBinaryPacket &p);
    void handle_asr_ended(const DoubaoBinaryPacket &p);
    void handle_chat_response(const DoubaoBinaryPacket &p);
    void handle_chat_ended(const DoubaoBinaryPacket &p);

    void start_connection();
    void restart_connection_and_session();
    void finish_connection();
    void start_session(DoubaoTurnConfig const &turn_config);
    void finish_session();
    void send_hello(std::string hello);
    void send_task_audio(int16_t *data, size_t size);
    void send_protocol_tts_text(bool start, bool end, std::string str);
    void send_text_query(std::string str);
    void send_protocol_external_context(std::string str);
    void drop_current_tts_sentence();

    void cache_microphone_frame(int16_t *pcm, size_t sample_count);
    void flush_cached_microphone_frames();
    void join_reconnect_thread();
    void emit_status(std::string text) const;

    DoubaoConfig config_;
    DoubaoTurnConfig turn_config_;
    DoubaoWsTransport transport_;
    std::unique_ptr<DoubaoSessionState> state_;

    voice_dialog::BackendEventHandler event_handler_;
    std::string hello_text_;
};

} // namespace konodoki
