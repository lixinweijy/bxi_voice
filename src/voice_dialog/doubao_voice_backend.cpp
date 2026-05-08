#include "voice_dialog/backends/doubao_voice_backend.hpp"

#include "DoubaoSession.hpp"

namespace konodoki::voice_dialog
{

std::string DoubaoVoiceDialogFactory::backend_id() const
{
    return "doubao";
}

std::shared_ptr<IVoiceDialogSession>
DoubaoVoiceDialogFactory::create(boost::json::value &connection_config,
                                 VoiceDialogSessionOptions options)
{
    DoubaoSessionOptions doubao_opts;
    doubao_opts.on_tts = std::move(options.on_tts_audio);
    doubao_opts.on_custom_reply = std::move(options.on_user_speech_end);
    doubao_opts.on_response = std::move(options.on_model_response);
    doubao_opts.hello_text = std::move(options.hello_text);
    return std::make_shared<DoubaoSession>(connection_config,
                                             std::move(doubao_opts));
}

void register_doubao_voice_backend()
{
    VoiceDialogBackendRegistry::instance().register_backend(
        std::make_unique<DoubaoVoiceDialogFactory>());
}

namespace
{
struct DoubaoBackendAutoRegister {
    DoubaoBackendAutoRegister()
    {
        register_doubao_voice_backend();
    }
};
DoubaoBackendAutoRegister g_register_doubao;
} // namespace

} // namespace konodoki::voice_dialog
