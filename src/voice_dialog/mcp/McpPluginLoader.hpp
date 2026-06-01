#pragma once

#include "voice_dialog/VoiceDialogMcp.hpp"
#include <functional>
#include <string>
#include <vector>

namespace konodoki::voice_dialog
{

using McpStatusCallback = std::function<void(std::string const &status)>;

struct McpStdioServerConfig {
    std::string name;
    std::string command;
    std::vector<std::string> args;
};

struct McpLoaderConfig {
    std::vector<std::string> plugin_dirs;
    std::vector<std::string> plugins;
    std::vector<McpStdioServerConfig> stdio_servers;
};

std::vector<VoiceDialogMcpTool>
load_mcp_tools(McpLoaderConfig const &config,
               McpStatusCallback status_cb = {});

std::vector<VoiceDialogMcpTool>
load_mcp_tools_from_directory(std::string const &directory,
                              McpStatusCallback status_cb = {});

std::vector<VoiceDialogMcpTool>
load_mcp_tools_from_plugin(std::string const &path,
                           McpStatusCallback status_cb = {});

} // namespace konodoki::voice_dialog
