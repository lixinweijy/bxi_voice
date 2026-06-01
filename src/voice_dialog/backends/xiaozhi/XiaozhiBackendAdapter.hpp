#pragma once

#include "VoiceBackend.hpp"
#include "backends/xiaozhi/xiaozhi_config.hpp"
#include "xiaozhi_realtime_transport.hpp"
#include <nlohmann/json.hpp>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace konodoki
{

struct XiaozhiSessionState;
class XiaozhiOpusCodec;

class XiaozhiBackendAdapter : public voice_dialog::VoiceBackend {
public:
    XiaozhiBackendAdapter(XiaozhiBackendConnectionConfig config,
                  XiaozhiTurnConfig turn_config,
                  voice_dialog::VoiceBackendOptions options);
    ~XiaozhiBackendAdapter() override;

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
    void handle_text_message(std::string message);
    void handle_binary_message(std::vector<uint8_t> payload);
    void send_start_listen_if_ready();
    void send_mcp_tools_if_ready(nlohmann::json id, bool force = false);
    bool should_wait_for_mcp_initialize() const;
    void handle_mcp_message(nlohmann::json const &payload);
    void handle_mcp_initialize(nlohmann::json id,
                               nlohmann::json const &params);
    void emit_status(std::string text) const;

    XiaozhiProtocolConfig config_;
    XiaozhiTurnConfig turn_config_;
    XiaozhiRealtimeTransport transport_;
    voice_dialog::VoiceBackendOptions options_;
    std::unique_ptr<XiaozhiSessionState> state_;
    std::unique_ptr<XiaozhiOpusCodec> opus_codec_;
};

} // namespace konodoki
