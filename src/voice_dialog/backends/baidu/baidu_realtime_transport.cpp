#include "baidu_realtime_transport.hpp"

#include <sstream>
#include <stdexcept>
#include <utility>

namespace konodoki
{

namespace
{
std::string make_target(BaiduConnectionConfig const &config)
{
    std::ostringstream oss;
    oss << config.target << "?model=" << config.model;
    if (!config.access_token.empty())
        oss << "&access_token=" << config.access_token;
    return oss.str();
}

std::string make_url(std::string const &host, std::string const &port,
                     std::string const &target)
{
    return "wss://" + host + ":" + port + target;
}
} // namespace

BaiduRealtimeTransport::BaiduRealtimeTransport(BaiduConnectionConfig config)
    : config_(std::move(config))
    , client_("百度")
{
    client_.set_tls_config({ config_.tls_version });
    client_.set_text_handler([this](std::string message) {
        if (message_handler_) {
            message_handler_(std::move(message));
        }
    });
}

void BaiduRealtimeTransport::set_message_handler(
    std::function<void(std::string)> on_message)
{
    message_handler_ = std::move(on_message);
}

void BaiduRealtimeTransport::connect()
{
    voice_dialog::RealtimeWsClient::Headers headers;
    headers["User-Agent"] = "bxi-voice";
    if (!config_.authorization.empty()) {
        headers["Authorization"] = config_.authorization;
    } else if (!config_.api_key.empty()) {
        headers["Authorization"] = "Bearer " + config_.api_key;
    }

    client_.connect(make_url(config_.host, config_.port, make_target(config_)),
                    std::move(headers));
}

void BaiduRealtimeTransport::run()
{
    client_.run();
}

void BaiduRealtimeTransport::stop()
{
    client_.stop();
}

void BaiduRealtimeTransport::write_json(nlohmann::json const &message)
{
    write_text(message.dump());
}

void BaiduRealtimeTransport::write_text(std::string message)
{
    client_.send_text(std::move(message));
}

} // namespace konodoki
