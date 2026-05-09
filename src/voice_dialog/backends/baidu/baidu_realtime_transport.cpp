#include "voice_dialog/backends/baidu/baidu_realtime_transport.hpp"

#include <boost/json/serialize.hpp>
#include <iostream>
#include <ng-log/logging.h>
#include <openssl/err.h>
#include <openssl/ssl.h>
#include <sstream>
#include <stdexcept>
#include <utility>

namespace konodoki
{

namespace
{
std::string json_string(boost::json::value const &value, char const *key,
                        std::string fallback = {})
{
    if (!value.is_object())
        return fallback;
    auto const &obj = value.as_object();
    auto *found = obj.if_contains(key);
    if (!found || !found->is_string())
        return fallback;
    return std::string(found->as_string().c_str());
}

boost::json::value const &baidu_config(boost::json::value const &config)
{
    if (!config.is_object())
        return config;
    auto const &obj = config.as_object();
    auto *nested = obj.if_contains("baidu");
    return nested && nested->is_object() ? *nested : config;
}

std::string make_target(boost::json::value const &cfg)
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
} // namespace

BaiduRealtimeTransport::BaiduRealtimeTransport(boost::json::value &config_jv)
    : ctx_(ssl::context::tlsv12_client)
    , ws_(ioc_, ctx_)
{
    connect(config_jv);
    read_loop();
}

void BaiduRealtimeTransport::set_message_handler(
    std::function<void(std::string)> on_message)
{
    message_handler_ = std::move(on_message);
}

void BaiduRealtimeTransport::connect(boost::json::value &config_jv)
{
    auto const &cfg = baidu_config(config_jv);
    std::string host = json_string(cfg, "host", "aip.baidubce.com");
    std::string port = json_string(cfg, "port", "443");
    std::string target = make_target(cfg);
    std::string api_key = json_string(cfg, "api_key");
    std::string authorization = json_string(cfg, "authorization");

    try {
        LOG(INFO) << "正在连接百度实时语音对话: " << host << target;
        std::cout << "正在连接百度实时语音对话" << std::endl;
        tcp::resolver resolver{ ioc_ };
        auto const results = resolver.resolve(host, port);
        beast::get_lowest_layer(ws_).connect(results);
        if (!SSL_set_tlsext_host_name(ws_.next_layer().native_handle(),
                                      host.c_str())) {
            throw boost::system::system_error(
                static_cast<int>(::ERR_get_error()),
                boost::asio::error::get_ssl_category());
        }
        ws_.next_layer().handshake(ssl::stream_base::client);

        struct HeaderDecorator {
            std::string api_key;
            std::string authorization;

            void operator()(websocket::request_type &req) const
            {
                req.set(boost::beast::http::field::user_agent,
                        "BoostBeastClient");
                if (!authorization.empty()) {
                    req.set(boost::beast::http::field::authorization,
                            authorization);
                } else if (!api_key.empty()) {
                    req.set(boost::beast::http::field::authorization,
                            "Bearer " + api_key);
                }
            }
        };
        ws_.set_option(websocket::stream_base::decorator(
            HeaderDecorator{ api_key, authorization }));
        ws_.handshake(host, target);
        LOG(INFO) << "成功连接百度实时语音对话: " << host << target;
        std::cout << "成功连接百度实时语音对话" << std::endl;
    } catch (std::exception const &e) {
        LOG(ERROR) << "百度 WebSocket 握手失败: " << e.what();
        std::cout << "百度 WebSocket 握手失败: " << e.what() << std::endl;
        throw;
    }
}

void BaiduRealtimeTransport::run()
{
    try {
        ioc_.run();
    } catch (std::exception const &e) {
        LOG(ERROR) << "百度 IO 上下文运行异常: " << e.what();
    }
}

void BaiduRealtimeTransport::stop()
{
    beast::error_code ec;
    ws_.close(websocket::close_code::normal, ec);
    if (ec) {
        LOG(ERROR) << "百度 WebSocket 关闭失败: " << ec.message();
    } else {
        LOG(INFO) << "百度 WebSocket 已关闭";
    }
    ws_.next_layer().next_layer().socket().close(ec);
    ioc_.stop();
    thread_pool_.join();
}

void BaiduRealtimeTransport::write_json(boost::json::value const &message)
{
    write_text(boost::json::serialize(message));
}

void BaiduRealtimeTransport::write_text(std::string message)
{
    boost::asio::post(ioc_, [this, message = std::move(message)]() mutable {
        beast::error_code ec;
        ws_.text(true);
        ws_.write(boost::asio::buffer(message), ec);
        if (ec) {
            LOG(ERROR) << "百度 WebSocket 发送失败: " << ec.message();
        } else {
            LOG(INFO) << "[百度发送消息]" << std::endl << message;
        }
    });
}

void BaiduRealtimeTransport::read_loop()
{
    ws_.async_read(buffer_, [this](beast::error_code ec,
                                   std::size_t /*bytes_transferred*/) {
        if (ec) {
            LOG(ERROR) << "百度 WebSocket 连接断开: " << ec.message();
            std::cerr << "百度 WebSocket 连接断开: " << ec.message()
                      << std::endl;
            return;
        }

        std::string message = beast::buffers_to_string(buffer_.data());
        buffer_.consume(buffer_.size());
        read_loop();
        net::post(strand_, [this, message = std::move(message)]() mutable {
            if (message_handler_) {
                message_handler_(std::move(message));
            }
        });
    });
}

} // namespace konodoki
