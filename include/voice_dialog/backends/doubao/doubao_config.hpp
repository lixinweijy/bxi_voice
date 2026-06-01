#pragma once

#include <boost/json.hpp>
#include <string>

namespace konodoki
{

struct DoubaoConnectConfig {
    std::string scheme;
    std::string host;
    std::string port;
    std::string target{ "/" };
    boost::json::object header_template;
    std::string public_key_path;

    boost::json::object make_headers() const;
};

struct DoubaoConfig {
    DoubaoConnectConfig websocket;
};

DoubaoConfig read_doubao_config(boost::json::value const &config);

} // namespace konodoki
