#include "voice_dialog/backends/baidu/baidu_voice_backend.hpp"

#include "voice_dialog/backends/baidu/BaiduSession.hpp"

namespace konodoki::voice_dialog
{

std::string BaiduVoiceDialogFactory::backend_id() const
{
    return "baidu";
}

std::shared_ptr<IVoiceDialogSession>
BaiduVoiceDialogFactory::create(boost::json::value &connection_config,
                                VoiceDialogSessionOptions options)
{
    return std::make_shared<BaiduSession>(connection_config,
                                          std::move(options));
}

void register_baidu_voice_backend()
{
    VoiceDialogBackendRegistry::instance().register_backend(
        std::make_unique<BaiduVoiceDialogFactory>());
}

} // namespace konodoki::voice_dialog
