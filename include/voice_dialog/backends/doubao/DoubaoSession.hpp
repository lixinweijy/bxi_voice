#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <mutex>
#include <thread>
#include <vector>

#include "voice_dialog/backends/doubao/doubao_event_processor.hpp"
#include "voice_dialog/backends/doubao/doubao_ws_transport.hpp"
#include "voice_dialog/IVoiceDialogSession.hpp"
#include <boost/json.hpp>
#include <functional>
#include <string>

namespace konodoki
{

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

    /** @deprecated 请优先使用 IVoiceDialogSession::usage_report */
    std::string getUsage() const;

    void StartConnection();
    void FinishConnection();
    void StartSession(boost::json::value &session_jv,
                      std::function<void(void)> interrup_speaker_fuc);
    void FinishSession();
    void SayHello(std::string hello);
    void TaskRequest(int16_t *data, size_t size);
    void ChatTTSText(bool start, bool end, std::string str);
    void ChatTextQuery(std::string str);
    void ChatRAGText(std::string str);
    void LostOneSentence();

private:
    void cache_microphone_frame(int16_t *pcm, size_t sample_count);
    void flush_cached_microphone_frames();
    void join_reconnect_thread();

    DoubaoWsTransport transport_;
    DoubaoEventProcessor processor_;
    std::atomic_bool reconnecting_after_wake_{ false };
    std::mutex reconnect_thread_mtx_;
    std::thread reconnect_thread_;
    std::mutex cached_audio_mtx_;
    std::deque<std::vector<int16_t>> cached_audio_frames_;
    size_t cached_audio_samples_{ 0 };
};

} // namespace konodoki
