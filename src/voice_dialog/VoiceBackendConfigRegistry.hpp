#pragma once

#include "VoiceBackendConfig.hpp"

#include <memory>
#include <mutex>
#include <nlohmann/json.hpp>
#include <string>
#include <unordered_map>

namespace konodoki::voice_dialog
{

struct VoiceBackendConfigInput {
    std::string config_file_path;
    std::string config_dir;
    nlohmann::json const &connection_json;
    nlohmann::json const &session_json;
};

class VoiceBackendConfigParser {
public:
    virtual ~VoiceBackendConfigParser() = default;

    virtual std::string backend_id() const = 0;

    virtual VoiceBackendConnectionConfig
    read_connection_config(VoiceBackendConfigInput const &input) const = 0;

    virtual VoiceBackendTurnConfig
    read_turn_config(VoiceBackendConfigInput const &input) const = 0;
};

class VoiceBackendConfigRegistry {
public:
    static VoiceBackendConfigRegistry &instance();

    void register_parser(std::unique_ptr<VoiceBackendConfigParser> parser);

    /** @return nullptr 若未注册 */
    VoiceBackendConfigParser *find(std::string const &backend_id) const;

private:
    VoiceBackendConfigRegistry() = default;

    mutable std::mutex mu_;
    std::unordered_map<std::string, std::unique_ptr<VoiceBackendConfigParser>>
        parsers_;
};

} // namespace konodoki::voice_dialog
