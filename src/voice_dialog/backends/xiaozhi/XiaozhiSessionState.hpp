#pragma once

#include <cstddef>
#include <nlohmann/json.hpp>
#include <string>

namespace konodoki
{

struct XiaozhiSessionState {
    std::string session_id;
    std::string listen_mode{ "auto" };
    std::string usage_report;
    nlohmann::json runtime_capabilities;
    bool hello_confirmed{ false };
    bool hello_sent{ false };
    bool mcp_initialized{ false };
    bool mcp_tools_sent{ false };
    bool transport_connected{ false };
    bool conversation_requested{ false };
    bool listen_started{ false };
    size_t uploaded_audio_frames{};
    size_t uploaded_opus_frames{};
    size_t received_binary_frames{};
};

} // namespace konodoki
