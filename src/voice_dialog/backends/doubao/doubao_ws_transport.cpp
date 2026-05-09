#include "voice_dialog/backends/doubao/doubao_ws_transport.hpp"

#include <ng-log/logging.h>
#include <cstdio>
#include <iostream>
#include <openssl/ssl.h>

namespace konodoki
{

DoubaoWsTransport::DoubaoWsTransport(boost::json::value &config_jv)
    : ctx_(ssl::context::tlsv12_client)
    , ws_(ioc_, ctx_)
{
    try {
        boost::json::value ws_connect_config =
            config_jv.at("ws_connect_config");
        boost::json::value header = ws_connect_config.at("headers");

        std::string host = ws_connect_config.at("host").as_string().c_str();
        std::string port = ws_connect_config.at("port").as_string().c_str();
        std::string target = ws_connect_config.at("target").as_string().c_str();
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
            boost::json::value const &header;
            std::string &logid;

            void operator()(boost::beast::websocket::request_type &req) const
            {
                printf("发送连接请求\r\n");

                req.set("X-Api-App-ID",
                        header.at("X-Api-App-ID").as_string().c_str());
                req.set("X-Api-Access-Key",
                        header.at("X-Api-Access-Key").as_string().c_str());
                req.set("X-Api-Resource-Id",
                        header.at("X-Api-Resource-Id").as_string().c_str());
                req.set("X-Api-App-Key",
                        header.at("X-Api-App-Key").as_string().c_str());
                req.set("X-Api-Connect-Id",
                        header.at("X-Api-Connect-Id").as_string().c_str());
                req.set(boost::beast::http::field::user_agent,
                        "BoostBeastClient");
            }

            void operator()(boost::beast::websocket::response_type &res) const
            {
                printf("收到连接响应\r\n");
                auto it = res.find("X-Tt-Logid");
                if (it != res.end()) {
                    logid = std::string(it->value());
                }
            }
        };
        std::string logid;
        ws_.set_option(websocket::stream_base::decorator(
            HeaderDecorator{ header, logid }));
        ws_.handshake(host, target);
        LOG(INFO) << "成功连接至火山方舟，LogID: " << logid << std::endl;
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
    beast::error_code ec;
    ws_.close(websocket::close_code::normal, ec);
    if (ec) {
        LOG(ERROR) << "WebSocket 关闭失败: " << ec.message();
    }
    ws_.next_layer().next_layer().socket().close(ec);
    ioc_.stop();
    thread_pool_.join();
}

void DoubaoWsTransport::write_sync(const std::vector<uint8_t> &bytes)
{
    ws_.write(boost::asio::buffer(bytes));
}

void DoubaoWsTransport::write_async(std::vector<uint8_t> bytes)
{
    boost::asio::post(ioc_, [this, bytes = std::move(bytes)]() mutable {
        beast::error_code ec;
        ws_.write(boost::asio::buffer(bytes), ec);
        if (ec) {
            LOG(ERROR) << "异步发送失败: " << ec.message();
        }
    });
}

void DoubaoWsTransport::read_loop()
{
    ws_.async_read(buffer_, [this](beast::error_code ec,
                                   std::size_t /*bytes_transferred*/) {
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
