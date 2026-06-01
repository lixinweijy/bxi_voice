#pragma once

#include "voice_dialog/IVoiceDialogSession.hpp"
#include "voice_dialog/backends/baidu/baidu_realtime_transport.hpp"
#include "voice_dialog/json.hpp"
#include <cstdint>
#include <functional>
#include <string>

namespace konodoki
{

class BaiduSession : public voice_dialog::IVoiceDialogSession {
public:
    BaiduSession(Json &connection_config,
                 voice_dialog::VoiceDialogSessionOptions options);

    void run() override;
    void stop() override;
    std::string usage_report() const override;

    void begin_backend_connection() override;
    void end_backend_connection() override;
    void begin_conversation(Json &session_config,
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
    void handle_message(std::string message);
    JsonObject make_default_session_update(
        Json &session_config) const;

    BaiduRealtimeTransport transport_;
    voice_dialog::VoiceDialogSessionOptions options_;
    std::function<void()> on_user_barge_in_;
    std::string usage_report_;
    std::string response_text_buffer_;
    std::string last_response_text_;
    bool response_text_delivered_{ false };
    size_t uploaded_audio_frames_{};
};

} // namespace konodoki
