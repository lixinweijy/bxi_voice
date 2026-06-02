#pragma once

#include <map>
#include <string>

namespace konodoki
{

struct DoubaoConnectConfig {
    std::string scheme;
    std::string host;
    std::string port;
    std::string target{ "/" };
    std::map<std::string, std::string> header_template;
    std::string public_key_path;
    std::string tls_version;
    bool generate_auth_headers{ true };

    std::map<std::string, std::string> make_headers() const;
};

struct DoubaoConfig {
    DoubaoConnectConfig websocket;
};

class DoubaoSessionTemplate {
public:
    DoubaoSessionTemplate() = default;
    explicit DoubaoSessionTemplate(std::string value);

    std::string start_payload(std::string const &dialog_id) const;

private:
    std::string value_;
};

struct DoubaoTurnConfig {
    DoubaoSessionTemplate session_template;
};

} // namespace konodoki
