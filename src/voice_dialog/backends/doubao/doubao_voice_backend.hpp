#pragma once

#include "VoiceBackendRegistry.hpp"

namespace konodoki::voice_dialog
{

class DoubaoVoiceDialogFactory final : public VoiceBackendFactory {
public:
    explicit DoubaoVoiceDialogFactory(std::string backend_id = "bxi");

    std::string backend_id() const override;

    std::shared_ptr<VoiceBackend>
    create(VoiceBackendConnectionConfig const &connection_config,
           VoiceBackendTurnConfig const &turn_config,
           VoiceBackendOptions options) override;

private:
    std::string backend_id_;
};

/** 向 VoiceDialogBackendRegistry 注册BXI后端（幂等）。 */
void register_doubao_voice_backend();

} // namespace konodoki::voice_dialog
