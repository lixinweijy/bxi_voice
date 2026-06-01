#include "voice_dialog/backends/doubao/doubao_ws_transport.hpp"

#include <cstdio>
#include <iostream>
#include <ng-log/logging.h>
#include <openssl/err.h>
#include <openssl/ssl.h>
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

std::string infer_scheme(std::string scheme, std::string const &port)
{
    if (!scheme.empty())
        return scheme;
    return port == "443" ? "wss" : "ws";
}

struct HeaderDecorator {
    boost::json::value const &header;
    std::string &logid;

    void operator()(websocket::request_type &req) const
    {
        printf("发送连接请求\r\n");

        if (header.is_object()) {
            for (auto const &kv : header.as_object()) {
                if (!kv.value().is_string()) {
                    continue;
                }
                auto const name = kv.key();
                auto const &value = kv.value().as_string();
                req.set(beast::string_view(name.data(), name.size()),
                        beast::string_view(value.data(), value.size()));
            }
        }

        req.set(boost::beast::http::field::user_agent, "BoostBeastClient");
    }

    void operator()(websocket::response_type &res) const
    {
        printf("收到连接响应\r\n");
        auto it = res.find("X-Tt-Logid");
        if (it != res.end()) {
            logid = std::string(it->value());
        }
    }
};
} // namespace

DoubaoWsTransport::DoubaoWsTransport(boost::json::value &config_jv)
    : ctx_(ssl::context::tlsv12_client)
{
    try {
        boost::json::value ws_connect_config =
            config_jv.at("ws_connect_config");
        boost::json::value header = ws_connect_config.at("headers");

        std::string host = json_string(ws_connect_config, "host");
        std::string port = json_string(ws_connect_config, "port");
        std::string target = json_string(ws_connect_config, "target", "/");
        std::string scheme = json_string(ws_connect_config, "scheme");
        if (scheme.empty()) {
            scheme = json_string(ws_connect_config, "protocol");
        }
        scheme = infer_scheme(scheme, port);
        if (host.empty() || port.empty()) {
            throw std::runtime_error("doubao ws_connect_config.host/port is required");
        }
        if (target.empty()) {
            target = "/";
        }

        tcp::resolver resolver{ ioc_ };
        auto const results = resolver.resolve(host, port);

        std::string logid;
        if (scheme == "ws") {
            plain_ws_ =
                std::make_unique<websocket::stream<beast::tcp_stream>>(ioc_);
            beast::get_lowest_layer(*plain_ws_).connect(results);
            plain_ws_->set_option(websocket::stream_base::decorator(
                HeaderDecorator{ header, logid }));
            plain_ws_->handshake(host, target);
        } else if (scheme == "wss") {
            ssl_ws_ = std::make_unique<
                websocket::stream<beast::ssl_stream<beast::tcp_stream>>>(
                ioc_, ctx_);
            beast::get_lowest_layer(*ssl_ws_).connect(results);
            if (!SSL_set_tlsext_host_name(
                    ssl_ws_->next_layer().native_handle(), host.c_str())) {
                throw boost::system::system_error(
                    static_cast<int>(::ERR_get_error()),
                    boost::asio::error::get_ssl_category());
            }
            ssl_ws_->next_layer().handshake(ssl::stream_base::client);
            ssl_ws_->set_option(websocket::stream_base::decorator(
                HeaderDecorator{ header, logid }));
            ssl_ws_->handshake(host, target);
        } else {
            throw std::runtime_error("unsupported doubao websocket scheme: " +
                                     scheme);
        }

        LOG(INFO) << "成功连接至" << (scheme == "wss" ? "wss" : "ws")
                  << "服务器，LogID: " << logid << std::endl;
    } catch (std::exception const &e) {
        LOG(ERROR) << "握手失败，错误信息: " << e.what() << std::endl;
    }
    read_loop();
}

void DoubaoWsTransport::set_packet_handler(
    std::function<void(DoubaoBinaryPacket)> on_packet_on_strand)
{
    packet_handler_ = std::move(on_packet_on_strand);
}

void DoubaoWsTransport::run()
{
    try {
        ioc_.run();
    } catch (const std::exception &e) {
        LOG(ERROR) << "IO 上下文运行异常: " << e.what();
    }
}

void DoubaoWsTransport::stop()
{
    bool expected = false;
    if (!stopped_.compare_exchange_strong(expected, true)) {
        return;
    }

    beast::error_code ec;
    if (plain_ws_) {
        try {
            beast::get_lowest_layer(*plain_ws_).cancel();
        } catch (const std::exception &) {
        }
        plain_ws_->next_layer().socket().shutdown(tcp::socket::shutdown_both,
                                                  ec);
        ec.clear();
        plain_ws_->next_layer().socket().close(ec);
    } else if (ssl_ws_) {
        try {
            beast::get_lowest_layer(*ssl_ws_).cancel();
        } catch (const std::exception &) {
        }
        ssl_ws_->next_layer().next_layer().socket().shutdown(
            tcp::socket::shutdown_both, ec);
        ec.clear();
        ssl_ws_->next_layer().next_layer().socket().close(ec);
    }

    ioc_.stop();
    thread_pool_.stop();
    thread_pool_.join();
}

void DoubaoWsTransport::write_sync(const std::vector<uint8_t> &bytes)
{
    if (stopped_.load()) {
        return;
    }

    beast::error_code ec;
    if (plain_ws_) {
        plain_ws_->write(boost::asio::buffer(bytes), ec);
    } else if (ssl_ws_) {
        ssl_ws_->write(boost::asio::buffer(bytes), ec);
    } else {
        return;
    }
    if (ec && !stopped_.load()) {
        LOG(ERROR) << "WebSocket 同步发送失败: " << ec.message();
    }
}

void DoubaoWsTransport::write_async(std::vector<uint8_t> bytes)
{
    if (stopped_.load()) {
        return;
    }

    boost::asio::post(ioc_, [this, bytes = std::move(bytes)]() mutable {
        if (stopped_.load()) {
            return;
        }

        beast::error_code ec;
        if (plain_ws_) {
            plain_ws_->write(boost::asio::buffer(bytes), ec);
        } else if (ssl_ws_) {
            ssl_ws_->write(boost::asio::buffer(bytes), ec);
        } else {
            return;
        }
        if (ec && !stopped_.load()) {
            LOG(ERROR) << "异步发送失败: " << ec.message();
        }
    });
}

void DoubaoWsTransport::read_loop()
{
    if (stopped_.load()) {
        return;
    }
    if (plain_ws_) {
        read_loop_plain();
    } else if (ssl_ws_) {
        read_loop_ssl();
    }
}

void DoubaoWsTransport::read_loop_plain()
{
    plain_ws_->async_read(buffer_, [this](beast::error_code ec,
                                          std::size_t /*bytes_transferred*/) {
        if (stopped_.load()) {
            return;
        }
        if (ec) {
            std::cerr << "连接断开: " << ec.message() << std::endl;
            return;
        }
        DoubaoBinaryPacket p = parse_doubao_packet(buffer_);
        read_loop();
        net::post(strand_, [this, p = std::move(p)]() mutable {
            if (packet_handler_) {
                packet_handler_(std::move(p));
            }
        });
    });
}

void DoubaoWsTransport::read_loop_ssl()
{
    ssl_ws_->async_read(buffer_, [this](beast::error_code ec,
                                        std::size_t /*bytes_transferred*/) {
        if (stopped_.load()) {
            return;
        }
        if (ec) {
            std::cerr << "连接断开: " << ec.message() << std::endl;
            return;
        }
        DoubaoBinaryPacket p = parse_doubao_packet(buffer_);
        read_loop();
        net::post(strand_, [this, p = std::move(p)]() mutable {
            if (packet_handler_) {
                packet_handler_(std::move(p));
            }
        });
    });
}

} // namespace konodoki
