#pragma once

#include "voice_dialog/IVoiceDialogSessionFactory.hpp"

namespace konodoki::voice_dialog
{

class XiaozhiVoiceDialogFactory final : public IVoiceDialogSessionFactory {
public:
    std::string backend_id() const override;

    std::shared_ptr<IVoiceDialogSession>
    create(boost::json::value &connection_config,
           VoiceDialogSessionOptions options) override;
};

void register_xiaozhi_voice_backend();

} // namespace konodoki::voice_dialog
