#pragma once

#include <functional>
#include <nlohmann/json.hpp>
#include <string>

namespace konodoki::voice_dialog
{

/** MCP 工具调用处理函数。参数是 MCP tools/call 的 arguments 对象。 */
using McpToolHandler =
    std::function<nlohmann::json(nlohmann::json const &)>;

/** 一个可暴露给支持 MCP 的后端的本地工具。 */
struct VoiceDialogMcpTool {
    std::string name;
    std::string description;
    nlohmann::json input_schema;
    McpToolHandler handler{};
};

} // namespace konodoki::voice_dialog

namespace konodoki
{
using VoiceDialogMcpTool = voice_dialog::VoiceDialogMcpTool;
using McpToolHandler = voice_dialog::McpToolHandler;
} // namespace konodoki
