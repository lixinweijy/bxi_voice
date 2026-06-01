#include "voice_dialog/backends/doubao/doubao_ws_transport.hpp"

#include <iostream>
#include <memory>
#include <ng-log/logging.h>
#include <openssl/ssl.h>
#include <stdexcept>
#include <utility>

namespace konodoki
{

namespace
{
struct HeaderDecorator {
    boost::json::object headers;

    void operator()(websocket::request_type &req) const
    {
        for (auto const &kv : headers) {
            if (!kv.value().is_string()) {
                continue;
            }
            auto const name = kv.key();
            auto const &value = kv.value().as_string();
            req.set(beast::string_view(name.data(), name.size()),
                    beast::string_view(value.data(), value.size()));
        }

        req.set(boost::beast::http::field::user_agent, "BoostBeastClient");
    }
};
} // namespace

DoubaoWsTransport::DoubaoWsTransport(DoubaoConnectConfig config)
    : config_(std::move(config))
    , work_guard_(net::make_work_guard(ioc_))
    , ctx_(ssl::context::tlsv12_client)
{
    try {
        reconnecting_.store(true);
        connected_.store(connect_websocket());
        reconnecting_.store(false);
    } catch (std::exception const &e) {
        LOG(ERROR) << "握手失败，错误信息: " << e.what() << std::endl;
        connected_.store(false);
        reconnecting_.store(false);
    }
    if (connected_.load()) {
        read_loop();
    }
}

bool DoubaoWsTransport::connect_websocket()
{
    std::lock_guard<std::mutex> lock(write_mtx_);
    try {
        close_streams();
        buffer_.consume(buffer_.size());
        if (ioc_.stopped()) {
            ioc_.restart();
        }

        auto headers = config_.make_headers();

        tcp::resolver resolver{ ioc_ };
        auto const results = resolver.resolve(config_.host, config_.port);

        if (config_.scheme == "ws") {
            plain_ws_ =
                std::make_unique<websocket::stream<beast::tcp_stream>>(ioc_);
            beast::get_lowest_layer(*plain_ws_).connect(results);
            plain_ws_->set_option(websocket::stream_base::decorator(
                HeaderDecorator{ headers }));
            plain_ws_->handshake(config_.host, config_.target);
        } else if (config_.scheme == "wss") {
            ssl_ws_ = std::make_unique<
                websocket::stream<beast::ssl_stream<beast::tcp_stream>>>(ioc_,
                                                                         ctx_);
            beast::get_lowest_layer(*ssl_ws_).connect(results);
            if (!SSL_set_tlsext_host_name(ssl_ws_->next_layer().native_handle(),
                                          config_.host.c_str())) {
                throw boost::system::system_error(
                    static_cast<int>(::ERR_get_error()),
                    boost::asio::error::get_ssl_category());
            }
            ssl_ws_->next_layer().handshake(ssl::stream_base::client);
            ssl_ws_->set_option(websocket::stream_base::decorator(
                HeaderDecorator{ headers }));
            ssl_ws_->handshake(config_.host, config_.target);
        } else {
            throw std::runtime_error("unsupported doubao websocket scheme: " +
                                     config_.scheme);
        }

        return true;
    } catch (std::exception const &e) {
        LOG(ERROR) << "握手失败，错误信息: " << e.what() << std::endl;
        close_streams();
        return false;
    }
}

void DoubaoWsTransport::close_streams()
{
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
        plain_ws_.reset();
    }
    if (ssl_ws_) {
        try {
            beast::get_lowest_layer(*ssl_ws_).cancel();
        } catch (const std::exception &) {
        }
        ssl_ws_->next_layer().next_layer().socket().shutdown(
            tcp::socket::shutdown_both, ec);
        ec.clear();
        ssl_ws_->next_layer().next_layer().socket().close(ec);
        ssl_ws_.reset();
    }
}

void DoubaoWsTransport::mark_disconnected(beast::error_code const &ec)
{
    if (!connected_.exchange(false)) {
        return;
    }

    LOG(WARNING) << "WebSocket 连接断开: " << ec.message();
    std::lock_guard<std::mutex> lock(write_mtx_);
    close_streams();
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

    connected_.store(false);
    reconnecting_.store(false);
    work_guard_.reset();
    {
        std::lock_guard<std::mutex> lock(write_mtx_);
        if (plain_ws_) {
            try {
                beast::get_lowest_layer(*plain_ws_).cancel();
            } catch (const std::exception &) {
            }
        } else if (ssl_ws_) {
            try {
                beast::get_lowest_layer(*ssl_ws_).cancel();
            } catch (const std::exception &) {
            }
        }
        close_streams();
    }

    ioc_.stop();
    thread_pool_.stop();
    thread_pool_.join();
}

void DoubaoWsTransport::write_sync(const std::vector<uint8_t> &bytes)
{
    if (stopped_.load() || reconnecting_.load() || !connected_.load()) {
        return;
    }

    beast::error_code ec;
    {
        std::lock_guard<std::mutex> lock(write_mtx_);
        if (plain_ws_) {
            plain_ws_->write(boost::asio::buffer(bytes), ec);
        } else if (ssl_ws_) {
            ssl_ws_->write(boost::asio::buffer(bytes), ec);
        } else {
            return;
        }
    }
    if (ec && !stopped_.load()) {
        LOG(ERROR) << "WebSocket 同步发送失败: " << ec.message();
        mark_disconnected(ec);
    }
}

void DoubaoWsTransport::write_async(std::vector<uint8_t> bytes)
{
    if (stopped_.load() || reconnecting_.load() || !connected_.load()) {
        return;
    }

    boost::asio::post(ioc_, [this, bytes = std::move(bytes)]() mutable {
        if (stopped_.load() || reconnecting_.load() || !connected_.load()) {
            return;
        }

        beast::error_code ec;
        {
            std::lock_guard<std::mutex> lock(write_mtx_);
            if (plain_ws_) {
                plain_ws_->write(boost::asio::buffer(bytes), ec);
            } else if (ssl_ws_) {
                ssl_ws_->write(boost::asio::buffer(bytes), ec);
            } else {
                return;
            }
        }
        if (ec && !stopped_.load()) {
            LOG(ERROR) << "异步发送失败: " << ec.message();
            mark_disconnected(ec);
        }
    });
}

bool DoubaoWsTransport::reconnect_if_disconnected()
{
    if (stopped_.load() || connected_.load()) {
        return false;
    }

    std::unique_lock<std::mutex> lock(reconnect_mtx_, std::try_to_lock);
    if (!lock.owns_lock() || connected_.load()) {
        return false;
    }

    reconnecting_.store(true);
    bool ok = connect_websocket();
    connected_.store(ok);
    reconnecting_.store(false);
    if (ok) {
        read_loop();
    }
    return ok;
}

void DoubaoWsTransport::read_loop()
{
    if (stopped_.load() || !connected_.load()) {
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
            mark_disconnected(ec);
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
            mark_disconnected(ec);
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
