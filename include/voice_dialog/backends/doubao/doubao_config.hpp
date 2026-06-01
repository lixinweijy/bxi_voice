#pragma once

#include "voice_dialog/json.hpp"
#include <string>

namespace konodoki
{

struct DoubaoConnectConfig {
    std::string scheme;
    std::string host;
    std::string port;
    std::string target{ "/" };
    JsonObject header_template;
    std::string public_key_path;

    JsonObject make_headers() const;
};

struct DoubaoConfig {
    DoubaoConnectConfig websocket;
};

DoubaoConfig read_doubao_config(Json const &config);

} // namespace konodoki
