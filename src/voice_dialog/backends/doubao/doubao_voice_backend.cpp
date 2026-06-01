#include "doubao_voice_backend.hpp"

#include "DoubaoBackendAdapter.hpp"
#include "VoiceBackendConfigRegistry.hpp"
#include "doubao_config_reader.hpp"

namespace konodoki::voice_dialog
{

namespace
{
class DoubaoBackendConfigParser final : public VoiceBackendConfigParser {
public:
    std::string backend_id() const override
    {
        return "doubao";
    }

    VoiceBackendConnectionConfig
    read_connection_config(VoiceBackendConfigInput const &input) const override
    {
        VoiceBackendConnectionConfig cfg;
        cfg.backend_id = backend_id();
        cfg.config_file_path = input.config_file_path;
        cfg.config_dir = input.config_dir;
        cfg.data = VoiceBackendConfigValue::from(
            read_doubao_config(input.connection_json));
        return cfg;
    }

    VoiceBackendTurnConfig
    read_turn_config(VoiceBackendConfigInput const &input) const override
    {
        VoiceBackendTurnConfig cfg;
        cfg.data = VoiceBackendConfigValue::from(
            read_doubao_turn_config(input.session_json));
        return cfg;
    }
};
} // namespace

std::string DoubaoVoiceDialogFactory::backend_id() const
{
    return "doubao";
}

std::shared_ptr<VoiceBackend>
DoubaoVoiceDialogFactory::create(
    VoiceBackendConnectionConfig const &connection_config,
    VoiceBackendTurnConfig const &turn_config,
    VoiceBackendOptions options)
{
    DoubaoBackendAdapterOptions doubao_opts;
    doubao_opts.on_event = std::move(options.on_event);
    doubao_opts.hello_text = std::move(options.hello_text);
    return std::make_shared<DoubaoBackendAdapter>(
        connection_config.get<::konodoki::DoubaoConfig>(),
        turn_config.get<::konodoki::DoubaoTurnConfig>(
            connection_config.backend_id),
        std::move(doubao_opts));
}

void register_doubao_voice_backend()
{
    VoiceDialogBackendRegistry::instance().register_backend(
        std::make_unique<DoubaoVoiceDialogFactory>());
    VoiceBackendConfigRegistry::instance().register_parser(
        std::make_unique<DoubaoBackendConfigParser>());
}

} // namespace konodoki::voice_dialog
