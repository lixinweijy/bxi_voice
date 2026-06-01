#pragma once

#include "VoiceBackend.hpp"
#include "backends/baidu/baidu_config.hpp"
#include "baidu_realtime_transport.hpp"
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>

namespace konodoki
{

struct BaiduSessionState;

class BaiduBackendAdapter : public voice_dialog::VoiceBackend {
public:
    BaiduBackendAdapter(BaiduConnectionConfig config, BaiduTurnConfig turn_config,
                 voice_dialog::VoiceBackendOptions options);
    ~BaiduBackendAdapter() override;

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
    void handle_message(std::string message);
    void emit_status(std::string text) const;

    BaiduRealtimeTransport transport_;
    BaiduTurnConfig turn_config_;
    voice_dialog::VoiceBackendOptions options_;
    std::unique_ptr<BaiduSessionState> state_;
};

} // namespace konodoki
