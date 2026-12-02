#pragma once

#include "voice_dialog/VoiceDialogOptions.hpp"

#include <memory>
#include <string>

namespace konodoki::voice_dialog
{

/** 端到端语音对话编排器：音频设备 + 本地音频处理 + 可插拔云端后端。 */
class VoiceDialog {
public:
    explicit VoiceDialog(std::string config_file, VoiceDialogOptions options);

    explicit VoiceDialog(std::string config_file, std::string session_file,
                         VoiceDialogOptions options);

    VoiceDialog(std::string config_file, bool save_result = false,
                VoiceDialogCustomReply custom_reply = nullptr,
                VoiceDialogResponseCallback response_cb = nullptr,
                std::string hello = "");

    VoiceDialog(std::string config_file, std::string session_file,
                bool save_result = false,
                VoiceDialogCustomReply custom_reply = nullptr,
                VoiceDialogResponseCallback response_cb = nullptr,
                std::string hello = "");

    void Run();
    void Stop();
    void BeepAlarm();
    ~VoiceDialog();

private:
    class Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace konodoki::voice_dialog

namespace konodoki
{
using VoiceDialog = voice_dialog::VoiceDialog;
} // namespace konodoki
