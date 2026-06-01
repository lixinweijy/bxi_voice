#include "voice_dialog/backends/baidu/baidu_realtime_transport.hpp"

#include <iostream>
#include <ng-log/logging.h>
#include <sstream>
#include <stdexcept>
#include <utility>

namespace konodoki
{

namespace
{
std::string json_string(Json const &value, char const *key,
                        std::string fallback = {})
{
    if (!value.is_object())
        return fallback;
    auto *found = json_find(value, key);
    if (!found || !found->is_string())
        return fallback;
    return found->get<std::string>();
}

Json const &baidu_config(Json const &config)
{
    if (!config.is_object())
        return config;
    auto *nested = json_find(config, "baidu");
    return nested && nested->is_object() ? *nested : config;
}

std::string make_target(Json const &cfg)
{
    std::string target =
        json_string(cfg, "target", "/ws/2.0/speech/v1/realtime");
    std::string model = json_string(cfg, "model", "audio-realtime-far");
    std::string access_token = json_string(cfg, "access_token");

    std::ostringstream oss;
    oss << target << "?model=" << model;
    if (!access_token.empty())
        oss << "&access_token=" << access_token;
    return oss.str();
}

std::string make_url(std::string const &host, std::string const &port,
                     std::string const &target)
{
    return "wss://" + host + ":" + port + target;
}
} // namespace

BaiduRealtimeTransport::BaiduRealtimeTransport(Json &config_jv)
    : client_("百度")
{
    client_.set_text_handler([this](std::string message) {
        if (message_handler_) {
            message_handler_(std::move(message));
        }
    });
    connect(config_jv);
}

void BaiduRealtimeTransport::set_message_handler(
    std::function<void(std::string)> on_message)
{
    message_handler_ = std::move(on_message);
}

void BaiduRealtimeTransport::connect(Json &config_jv)
{
    auto const &cfg = baidu_config(config_jv);
    std::string host = json_string(cfg, "host", "aip.baidubce.com");
    std::string port = json_string(cfg, "port", "443");
    std::string target = make_target(cfg);
    std::string api_key = json_string(cfg, "api_key");
    std::string authorization = json_string(cfg, "authorization");

    RealtimeWsClient::Headers headers;
    headers["User-Agent"] = "bxi-voice";
    if (!authorization.empty()) {
        headers["Authorization"] = authorization;
    } else if (!api_key.empty()) {
        headers["Authorization"] = "Bearer " + api_key;
    }

    std::cout << "正在连接百度实时语音对话" << std::endl;
    client_.connect(make_url(host, port, target), std::move(headers));
    std::cout << "成功连接百度实时语音对话" << std::endl;
}

void BaiduRealtimeTransport::run()
{
    client_.run();
}

void BaiduRealtimeTransport::stop()
{
    client_.stop();
}

void BaiduRealtimeTransport::write_json(Json const &message)
{
    write_text(message.dump());
}

void BaiduRealtimeTransport::write_text(std::string message)
{
    client_.send_text(std::move(message));
}

} // namespace konodoki
