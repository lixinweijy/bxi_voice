#pragma once

#include "voice_dialog/VoiceDialogMcp.hpp"

#include <nlohmann/json.hpp>
#include <string>
#include <vector>

namespace konodoki
{

enum class XiaozhiMcpRequestType {
    Ignored,
    Initialize,
    ToolsList,
    ToolsCall
};

struct XiaozhiMcpRequest {
    XiaozhiMcpRequestType type{ XiaozhiMcpRequestType::Ignored };
    nlohmann::json id;
    nlohmann::json params;
    std::string tool_name;
    nlohmann::json tool_arguments;
};

XiaozhiMcpRequest decode_xiaozhi_mcp_request(nlohmann::json const &payload);
nlohmann::json make_xiaozhi_mcp_initialize_result_event(
    std::string const &session_id, nlohmann::json id);
nlohmann::json make_xiaozhi_mcp_tools_result_event(
    std::string const &session_id, nlohmann::json id,
    std::vector<voice_dialog::VoiceDialogMcpTool> const &tools);
nlohmann::json make_xiaozhi_mcp_result_event(std::string const &session_id,
                                             nlohmann::json id,
                                             nlohmann::json result);
nlohmann::json make_xiaozhi_mcp_error_event(std::string const &session_id,
                                            nlohmann::json id, int code,
                                            std::string message);
nlohmann::json make_xiaozhi_mcp_tool_arguments(
    nlohmann::json const &arguments,
    nlohmann::json const &runtime_capabilities);
nlohmann::json xiaozhi_mcp_capabilities(nlohmann::json const &params);
std::string xiaozhi_mcp_vision_url(nlohmann::json const &runtime_capabilities);

} // namespace konodoki
