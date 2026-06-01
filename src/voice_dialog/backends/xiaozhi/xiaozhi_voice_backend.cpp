#include "xiaozhi_voice_backend.hpp"

#include "XiaozhiBackendAdapter.hpp"
#include "VoiceBackendConfigRegistry.hpp"
#include "xiaozhi_config_reader.hpp"

namespace konodoki::voice_dialog
{

namespace
{
class XiaozhiBackendConfigParser final : public VoiceBackendConfigParser {
public:
    std::string backend_id() const override
    {
        return "xiaozhi";
    }

    VoiceBackendConnectionConfig
    read_connection_config(VoiceBackendConfigInput const &input) const override
    {
        VoiceBackendConnectionConfig cfg;
        cfg.backend_id = backend_id();
        cfg.config_file_path = input.config_file_path;
        cfg.config_dir = input.config_dir;
        cfg.data = VoiceBackendConfigValue::from(
            read_xiaozhi_backend_connection_config(input.connection_json,
                                                   input.session_json));
        return cfg;
    }

    VoiceBackendTurnConfig
    read_turn_config(VoiceBackendConfigInput const &input) const override
    {
        VoiceBackendTurnConfig cfg;
        cfg.data = VoiceBackendConfigValue::from(
            read_xiaozhi_turn_config(input.session_json));
        return cfg;
    }
};
} // namespace

std::string XiaozhiVoiceDialogFactory::backend_id() const
{
    return "xiaozhi";
}

std::shared_ptr<VoiceBackend>
XiaozhiVoiceDialogFactory::create(
    VoiceBackendConnectionConfig const &connection_config,
    VoiceBackendTurnConfig const &turn_config,
    VoiceBackendOptions options)
{
    return std::make_shared<XiaozhiBackendAdapter>(
        connection_config.get<::konodoki::XiaozhiBackendConnectionConfig>(),
        turn_config.get<::konodoki::XiaozhiTurnConfig>(
            connection_config.backend_id),
        std::move(options));
}

void register_xiaozhi_voice_backend()
{
    VoiceDialogBackendRegistry::instance().register_backend(
        std::make_unique<XiaozhiVoiceDialogFactory>());
    VoiceBackendConfigRegistry::instance().register_parser(
        std::make_unique<XiaozhiBackendConfigParser>());
}

} // namespace konodoki::voice_dialog
