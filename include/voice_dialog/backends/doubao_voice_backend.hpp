#pragma once

#include "voice_dialog/IVoiceDialogSessionFactory.hpp"

namespace konodoki::voice_dialog
{

class DoubaoVoiceDialogFactory final : public IVoiceDialogSessionFactory {
public:
    std::string backend_id() const override;
    std::shared_ptr<IVoiceDialogSession>
    create(boost::json::value &connection_config,
           VoiceDialogSessionOptions options) override;
};

/** 向 VoiceDialogBackendRegistry 注册豆包后端（幂等）。 */
void register_doubao_voice_backend();

} // namespace konodoki::voice_dialog
