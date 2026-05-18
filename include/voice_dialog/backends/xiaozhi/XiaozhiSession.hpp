#pragma once

#include "voice_dialog/IVoiceDialogSession.hpp"
#include "voice_dialog/backends/xiaozhi/xiaozhi_realtime_transport.hpp"
#include <boost/json.hpp>
#include <cstdint>
#include <functional>
#include <opus/opus.h>
#include <string>
#include <vector>

namespace konodoki
{

class XiaozhiSession : public voice_dialog::IVoiceDialogSession {
public:
    XiaozhiSession(boost::json::value &connection_config,
                  voice_dialog::VoiceDialogSessionOptions options);
    ~XiaozhiSession() override;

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
    void handle_text_message(std::string message);
    void handle_binary_message(std::vector<uint8_t> payload);
    void send_start_listen_if_ready();
    void send_mcp_tools_if_ready(boost::json::value id, bool force = false);
    bool should_wait_for_mcp_initialize() const;
    void handle_mcp_message(boost::json::object const &payload);
    void handle_mcp_initialize(boost::json::value id,
                               boost::json::object const &params);
    boost::json::object make_tool_arguments(
        boost::json::object const &arguments) const;
    void send_mcp_result(boost::json::value id, boost::json::value result);
    void send_mcp_error(boost::json::value id, int code,
                        std::string message);
    void init_opus_encoder();
    void init_opus_decoder(int sample_rate, int channels);
    int configured_tts_sample_rate() const;
    boost::json::object make_hello_event() const;
    boost::json::object make_listen_event(std::string state,
                                          std::string mode = {}) const;
    boost::json::object make_abort_event(std::string reason) const;

    boost::json::value config_;
    XiaozhiRealtimeTransport transport_;
    voice_dialog::VoiceDialogSessionOptions options_;
    std::function<void()> on_user_barge_in_;
    std::string session_id_;
    std::string listen_mode_{ "auto" };
    std::string usage_report_;
    boost::json::object runtime_capabilities_;
    bool hello_confirmed_{ false };
    bool hello_sent_{ false };
    bool mcp_initialized_{ false };
    bool mcp_tools_sent_{ false };
    bool conversation_requested_{ false };
    bool listen_started_{ false };
    OpusEncoder *opus_encoder_{ nullptr };
    OpusDecoder *opus_decoder_{ nullptr };
    std::vector<int16_t> pcm_encode_buffer_;
    int opus_sample_rate_{ 16000 };
    int opus_channels_{ 1 };
    int opus_frame_duration_ms_{ 60 };
    int opus_frame_samples_{ 960 };
    int opus_decode_sample_rate_{ 24000 };
    int opus_decode_channels_{ 1 };
    int opus_decode_max_frame_samples_{ 2880 };
    size_t uploaded_audio_frames_{};
    size_t uploaded_opus_frames_{};
    size_t received_binary_frames_{};
};

} // namespace konodoki
