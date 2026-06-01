#pragma once

#include "backends/xiaozhi/xiaozhi_config.hpp"

#include <nlohmann/json.hpp>
#include <string>

namespace konodoki
{

enum class XiaozhiTextEventType {
    Ignored,
    Hello,
    TtsStart,
    TtsStop,
    TtsSentenceStart,
    Mcp,
    Error
};

struct XiaozhiDecodedTextEvent {
    XiaozhiTextEventType type{ XiaozhiTextEventType::Ignored };
    std::string text;
    nlohmann::json payload;
    bool has_audio_params{ false };
    int sample_rate{};
    int channels{};
};

nlohmann::json make_xiaozhi_hello_event(
    XiaozhiProtocolConfig const &config);
nlohmann::json make_xiaozhi_listen_event(std::string const &session_id,
                                         std::string state,
                                         std::string mode = {});
nlohmann::json make_xiaozhi_abort_event(std::string const &session_id,
                                        std::string reason);
XiaozhiDecodedTextEvent decode_xiaozhi_text_event(
    std::string const &message);

} // namespace konodoki
