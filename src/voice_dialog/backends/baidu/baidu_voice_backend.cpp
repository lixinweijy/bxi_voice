#include "baidu_voice_backend.hpp"

#include "BaiduBackendAdapter.hpp"
#include "VoiceBackendConfigRegistry.hpp"
#include "baidu_config_reader.hpp"

namespace konodoki::voice_dialog
{

namespace
{
class BaiduBackendConfigParser final : public VoiceBackendConfigParser {
public:
    std::string backend_id() const override
    {
        return "baidu";
    }

    VoiceBackendConnectionConfig
    read_connection_config(VoiceBackendConfigInput const &input) const override
    {
        VoiceBackendConnectionConfig cfg;
        cfg.backend_id = backend_id();
        cfg.config_file_path = input.config_file_path;
        cfg.config_dir = input.config_dir;
        cfg.data = VoiceBackendConfigValue::from(
            read_baidu_connection_config(input.connection_json));
        return cfg;
    }

    VoiceBackendTurnConfig
    read_turn_config(VoiceBackendConfigInput const &input) const override
    {
        VoiceBackendTurnConfig cfg;
        cfg.data = VoiceBackendConfigValue::from(
            read_baidu_turn_config(input.session_json));
        return cfg;
    }
};
} // namespace

std::string BaiduVoiceDialogFactory::backend_id() const
{
    return "baidu";
}

std::shared_ptr<VoiceBackend>
BaiduVoiceDialogFactory::create(
    VoiceBackendConnectionConfig const &connection_config,
    VoiceBackendTurnConfig const &turn_config,
    VoiceBackendOptions options)
{
    return std::make_shared<BaiduBackendAdapter>(
        connection_config.get<::konodoki::BaiduConnectionConfig>(),
        turn_config.get<::konodoki::BaiduTurnConfig>(
            connection_config.backend_id),
        std::move(options));
}

void register_baidu_voice_backend()
{
    VoiceDialogBackendRegistry::instance().register_backend(
        std::make_unique<BaiduVoiceDialogFactory>());
    VoiceBackendConfigRegistry::instance().register_parser(
        std::make_unique<BaiduBackendConfigParser>());
}

} // namespace konodoki::voice_dialog
