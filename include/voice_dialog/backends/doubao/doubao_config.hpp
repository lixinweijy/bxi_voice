#pragma once

#include <nlohmann/json.hpp>
#include <string>

namespace konodoki
{

struct DoubaoConnectConfig {
    std::string scheme;
    std::string host;
    std::string port;
    std::string target{ "/" };
    nlohmann::json header_template;
    std::string public_key_path;

    nlohmann::json make_headers() const;
};

struct DoubaoConfig {
    DoubaoConnectConfig websocket;
};

DoubaoConfig read_doubao_config(nlohmann::json const &config);

} // namespace konodoki
