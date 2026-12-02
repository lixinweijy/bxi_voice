#include "voice_dialog/VoiceDialog.hpp"

#include "VoiceDialogRuntime.hpp"

namespace konodoki::voice_dialog
{

class VoiceDialog::Impl {
public:
    explicit Impl(std::string config_file, VoiceDialogOptions options)
        : runtime(std::move(config_file), std::move(options))
    {
    }

    Impl(std::string config_file, std::string session_file,
         VoiceDialogOptions options)
        : runtime(std::move(config_file), std::move(session_file),
                  std::move(options))
    {
    }

    VoiceDialogRuntime runtime;
};

VoiceDialog::VoiceDialog(std::string config_file, bool save_result,
                         VoiceDialogCustomReply custom_reply,
                         VoiceDialogResponseCallback response_cb,
                         std::string hello)
    : VoiceDialog(std::move(config_file),
                  VoiceDialogOptions(save_result, std::move(custom_reply),
                                     std::move(response_cb),
                                     std::move(hello)))
{
}

VoiceDialog::VoiceDialog(std::string config_file, std::string session_file,
                         bool save_result,
                         VoiceDialogCustomReply custom_reply,
                         VoiceDialogResponseCallback response_cb,
                         std::string hello)
    : VoiceDialog(std::move(config_file), std::move(session_file),
                  VoiceDialogOptions(save_result, std::move(custom_reply),
                                     std::move(response_cb),
                                     std::move(hello)))
{
}

VoiceDialog::VoiceDialog(std::string config_file, VoiceDialogOptions options)
    : impl_(std::make_unique<Impl>(std::move(config_file),
                                   std::move(options)))
{
}

VoiceDialog::VoiceDialog(std::string config_file, std::string session_file,
                         VoiceDialogOptions options)
    : impl_(std::make_unique<Impl>(std::move(config_file),
                                   std::move(session_file),
                                   std::move(options)))
{
}

void VoiceDialog::Run()
{
    impl_->runtime.Run();
}

void VoiceDialog::Stop()
{
    impl_->runtime.Stop();
}

void VoiceDialog::BeepAlarm()
{
    impl_->runtime.BeepAlarm();
}

VoiceDialog::~VoiceDialog() = default;

} // namespace konodoki::voice_dialog
