#include "voice_dialog/IVoiceDialogSessionFactory.hpp"
#include "voice_dialog/backends/baidu/baidu_voice_backend.hpp"
#include "voice_dialog/backends/doubao/doubao_voice_backend.hpp"
#include "voice_dialog/backends/xiaozhi/xiaozhi_voice_backend.hpp"

namespace konodoki::voice_dialog
{

namespace
{
void register_builtin_voice_backends()
{
    register_doubao_voice_backend();
    register_baidu_voice_backend();
    register_xiaozhi_voice_backend();
}

void ensure_builtin_voice_backends_registered()
{
    static std::once_flag once;
    std::call_once(once, register_builtin_voice_backends);
}
} // namespace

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
    ensure_builtin_voice_backends_registered();

    std::lock_guard<std::mutex> lock(mu_);
    auto it = backends_.find(backend_id);
    if (it == backends_.end())
        return nullptr;
    return it->second.get();
}

} // namespace konodoki::voice_dialog
