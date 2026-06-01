#pragma once

#include "voice_dialog/VoiceDialogMcp.hpp"

#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace konodoki::voice_dialog
{

class VoiceDialogCommandSink {
public:
    virtual ~VoiceDialogCommandSink() = default;

    virtual void send_tts_text(bool first_chunk, bool last_chunk,
                             std::string text) = 0;
    virtual void send_text(std::string text) = 0;
    virtual void send_external_context(std::string text) = 0;
};

using VoiceDialogCustomReply =
    std::function<bool(std::string const &, VoiceDialogCommandSink &)>;
using VoiceDialogResponseCallback = std::function<void(std::string const &)>;
using VoiceDialogStatusCallback = std::function<void(std::string const &)>;
using VoiceDialogWaitForUserCallback = std::function<void()>;

/** 端到端语音对话编排参数；后端由配置文件 `voice_provider` 选择。 */
struct VoiceDialogOptions {
    bool save_result{ false };
    VoiceDialogCustomReply custom_reply{};
    VoiceDialogResponseCallback response_cb{};
    VoiceDialogStatusCallback status_cb{};
    VoiceDialogWaitForUserCallback wait_for_user_cb{};
    std::string hello{};
    std::vector<VoiceDialogMcpTool> mcp_tools{};

    VoiceDialogOptions() = default;
    VoiceDialogOptions(bool save_res, VoiceDialogCustomReply custom_rep,
                       VoiceDialogResponseCallback resp_cb,
                       std::string hello_text)
        : save_result(save_res)
        , custom_reply(std::move(custom_rep))
        , response_cb(std::move(resp_cb))
        , hello(std::move(hello_text))
    {
    }

    void add_mcp_tool(VoiceDialogMcpTool tool)
    {
        mcp_tools.push_back(std::move(tool));
    }
};

} // namespace konodoki::voice_dialog

namespace konodoki
{
using VoiceDialogOptions = voice_dialog::VoiceDialogOptions;
using VoiceDialogCustomReply = voice_dialog::VoiceDialogCustomReply;
using VoiceDialogResponseCallback = voice_dialog::VoiceDialogResponseCallback;
using VoiceDialogStatusCallback = voice_dialog::VoiceDialogStatusCallback;
using VoiceDialogWaitForUserCallback =
    voice_dialog::VoiceDialogWaitForUserCallback;
using VoiceDialogMcpTool = voice_dialog::VoiceDialogMcpTool;
} // namespace konodoki
