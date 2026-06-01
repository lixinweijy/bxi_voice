#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <mutex>
#include <sstream>
#include <thread>
#include <vector>

#include "voice_dialog/backends/doubao/doubao_config.hpp"
#include "voice_dialog/backends/doubao/doubao_protocol.hpp"
#include "voice_dialog/backends/doubao/doubao_ws_transport.hpp"
#include "voice_dialog/IVoiceDialogSession.hpp"
#include <boost/json.hpp>
#include <functional>
#include <string>

namespace konodoki
{

using DoubaoSessionTTSCb = std::function<void(const std::vector<uint8_t> &)>;
using DoubaoSessionCustomReply = std::function<void(const std::string &)>;
using DoubaoSessionResponseCb = std::function<void(const std::string &)>;

/** 传入 DoubaoSession 的会话侧回调与问候语（由后端工厂组装）。 */
struct DoubaoSessionOptions {
    DoubaoSessionTTSCb on_tts{};
    DoubaoSessionCustomReply on_custom_reply{};
    DoubaoSessionResponseCb on_response{};
    std::string hello_text;
};

/** 豆包协议栈上的 IVoiceDialogSession 实现。 */
class DoubaoSession : public voice_dialog::IVoiceDialogSession {
public:
    DoubaoSession(boost::json::value &config_jv, DoubaoSessionOptions opts);
    ~DoubaoSession() override;

    void run() override;
    void stop() override;
    std::string usage_report() const override;

    void begin_backend_connection() override;
    void end_backend_connection() override;
    void begin_conversation(boost::json::value &session_config,
                            std::function<void()> on_user_barge_in) override;
    void end_conversation() override;
    void send_greeting(std::string text) override;
    void send_microphone_frame(int16_t *pcm, size_t sample_count) override;
    void push_tts_text(bool first_chunk, bool last_chunk,
                       std::string text) override;
    void push_text_query(std::string text) override;
    void push_external_context(std::string context_text) override;
    void notify_drop_current_tts_sentence() override;
    void notify_wake_word_detected(std::string keyword) override;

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
    void start_session(boost::json::value &session_jv,
                       std::function<void()> on_user_barge_in);
    void finish_session();
    void send_hello(std::string hello);
    void send_task_audio(int16_t *data, size_t size);
    void send_tts_text(bool start, bool end, std::string str);
    void send_text_query(std::string str);
    void send_external_context(std::string str);
    void drop_current_tts_sentence();

    void cache_microphone_frame(int16_t *pcm, size_t sample_count);
    void flush_cached_microphone_frames();
    void join_reconnect_thread();

    DoubaoConfig config_;
    DoubaoWsTransport transport_;

    DoubaoSessionTTSCb tts_cb_;
    DoubaoSessionCustomReply custom_reply_;
    DoubaoSessionResponseCb response_cb_;
    std::string hello_text_;

    std::string session_id_;
    bool session_started_{};
    std::string dialog_id_;
    boost::json::value session_config_snapshot_;
    bool has_session_config_snapshot_{ false };
    std::stringstream asr_stream_;
    std::stringstream chat_response_stream_;
    int64_t in_text_token_sum_{};
    int64_t in_audio_token_sum_{};
    int64_t out_text_token_sum_{};
    int64_t out_audio_token_sum_{};
    int64_t cached_text_token_sum_{};
    std::function<void()> on_user_barge_in_;
    std::function<void()> restart_on_user_barge_in_;
    int sentence_wait_ = 0;
    bool restarting_session_{ false };

    std::atomic_bool reconnecting_after_wake_{ false };
    std::mutex reconnect_thread_mtx_;
    std::thread reconnect_thread_;
    std::mutex cached_audio_mtx_;
    std::deque<std::vector<int16_t>> cached_audio_frames_;
    size_t cached_audio_samples_{ 0 };
};

} // namespace konodoki
