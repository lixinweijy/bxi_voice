#pragma once

#include "voice_dialog/IVoiceDialogSession.hpp"
#include <boost/json.hpp>
#include <string>
#include <vector>

namespace konodoki::voice_dialog
{

std::vector<VoiceDialogMcpTool>
load_mcp_tools_from_config(boost::json::value const &config);

std::vector<VoiceDialogMcpTool>
load_mcp_tools_from_directory(std::string const &directory);

std::vector<VoiceDialogMcpTool>
load_mcp_tools_from_plugin(std::string const &path);

} // namespace konodoki::voice_dialog
