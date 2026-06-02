#pragma once

#include <map>
#include <string>

namespace konodoki::voice_dialog
{

class MbedTlsHttpClient {
public:
    using Headers = std::map<std::string, std::string>;

    struct Response {
        int status_code{ 0 };
        std::string reason;
        Headers headers;
        std::string body;
    };

    explicit MbedTlsHttpClient(std::string tls_version = {});

    Response post(std::string const &url, Headers headers,
                  std::string const &body) const;

private:
    std::string tls_version_;
};

} // namespace konodoki::voice_dialog
