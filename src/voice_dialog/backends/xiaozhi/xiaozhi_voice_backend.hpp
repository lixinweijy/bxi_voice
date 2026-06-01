#pragma once

#include "VoiceBackendRegistry.hpp"

namespace konodoki::voice_dialog
{

class XiaozhiVoiceDialogFactory final : public VoiceBackendFactory {
public:
    std::string backend_id() const override;

    std::shared_ptr<VoiceBackend>
    create(VoiceBackendConnectionConfig const &connection_config,
           VoiceBackendTurnConfig const &turn_config,
           VoiceBackendOptions options) override;
};

void register_xiaozhi_voice_backend();

} // namespace konodoki::voice_dialog
