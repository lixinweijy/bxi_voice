#include "voice_dialog/IVoiceDialogSessionFactory.hpp"

namespace konodoki::voice_dialog
{

VoiceDialogBackendRegistry &VoiceDialogBackendRegistry::instance()
{
    static VoiceDialogBackendRegistry inst;
    return inst;
}

void VoiceDialogBackendRegistry::register_backend(
    std::unique_ptr<IVoiceDialogSessionFactory> factory)
{
    if (!factory)
        return;
    std::string id = factory->backend_id();
    std::lock_guard<std::mutex> lock(mu_);
    backends_[std::move(id)] = std::move(factory);
}

IVoiceDialogSessionFactory *
VoiceDialogBackendRegistry::find(std::string const &backend_id) const
{
    std::lock_guard<std::mutex> lock(mu_);
    auto it = backends_.find(backend_id);
    if (it == backends_.end())
        return nullptr;
    return it->second.get();
}

} // namespace konodoki::voice_dialog
