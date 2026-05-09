#include "voice_dialog/backends/xiaozhi/xiaozhi_voice_backend.hpp"

#include "voice_dialog/backends/xiaozhi/XiaozhiSession.hpp"

namespace konodoki::voice_dialog
{

std::string XiaozhiVoiceDialogFactory::backend_id() const
{
    return "xiaozhi";
}

std::shared_ptr<IVoiceDialogSession>
XiaozhiVoiceDialogFactory::create(boost::json::value &connection_config,
                                  VoiceDialogSessionOptions options)
{
    return std::make_shared<XiaozhiSession>(connection_config,
                                            std::move(options));
}

void register_xiaozhi_voice_backend()
{
    VoiceDialogBackendRegistry::instance().register_backend(
        std::make_unique<XiaozhiVoiceDialogFactory>());
}

} // namespace konodoki::voice_dialog
