#include "VoiceBackendConfigRegistry.hpp"

#include <utility>

namespace konodoki::voice_dialog
{

VoiceBackendConfigRegistry &VoiceBackendConfigRegistry::instance()
{
    static VoiceBackendConfigRegistry inst;
    return inst;
}

void VoiceBackendConfigRegistry::register_parser(
    std::unique_ptr<VoiceBackendConfigParser> parser)
{
    if (!parser)
        return;
    std::string id = parser->backend_id();
    std::lock_guard<std::mutex> lock(mu_);
    parsers_[std::move(id)] = std::move(parser);
}

VoiceBackendConfigParser *
VoiceBackendConfigRegistry::find(std::string const &backend_id) const
{
    std::lock_guard<std::mutex> lock(mu_);
    auto it = parsers_.find(backend_id);
    if (it == parsers_.end())
        return nullptr;
    return it->second.get();
}

} // namespace konodoki::voice_dialog
