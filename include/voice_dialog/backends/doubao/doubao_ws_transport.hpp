#pragma once

#include "voice_dialog/backends/doubao/doubao_protocol.hpp"
#include <boost/asio.hpp>
#include <boost/beast.hpp>
#include <boost/beast/core.hpp>
#include <boost/beast/ssl.hpp>
#include <boost/beast/websocket.hpp>
#include <boost/beast/websocket/ssl.hpp>
#include <boost/json.hpp>
#include <atomic>
#include <functional>
#include <memory>
#include <mutex>
#include <vector>

namespace konodoki
{

namespace beast = boost::beast;
namespace websocket = beast::websocket;
namespace net = boost::asio;
namespace ssl = net::ssl;
using tcp = net::ip::tcp;

/** WebSocket 传输：支持 ws/wss，读写二进制帧，上行交给回调解析后的 DoubaoBinaryPacket。 */
class DoubaoWsTransport {
public:
    explicit DoubaoWsTransport(boost::json::value &config_jv);

    void set_packet_handler(
        std::function<void(DoubaoBinaryPacket)> on_packet_on_strand);

    void run();
    void stop();

    void write_sync(const std::vector<uint8_t> &bytes);
    void write_async(std::vector<uint8_t> bytes);
    bool reconnect_if_disconnected();
    bool is_connected() const { return connected_.load(); }
    bool is_reconnecting() const { return reconnecting_.load(); }

    net::io_context &ioc() { return ioc_; }

private:
    void load_connect_config();
    bool connect_websocket();
    void close_streams();
    void mark_disconnected(beast::error_code const &ec);
    void read_loop();
    void read_loop_plain();
    void read_loop_ssl();

    std::atomic_bool stopped_{ false };
    std::atomic_bool connected_{ false };
    std::atomic_bool reconnecting_{ false };
    boost::json::value config_jv_;
    boost::json::value ws_connect_config_;
    boost::json::value base_header_;
    std::string host_;
    std::string port_;
    std::string target_;
    std::string scheme_;
    mutable std::mutex reconnect_mtx_;
    mutable std::mutex write_mtx_;
    net::io_context ioc_;
    net::executor_work_guard<net::io_context::executor_type> work_guard_;
    ssl::context ctx_;
    std::unique_ptr<websocket::stream<beast::tcp_stream>> plain_ws_;
    std::unique_ptr<websocket::stream<beast::ssl_stream<beast::tcp_stream>>>
        ssl_ws_;
    beast::flat_buffer buffer_;
    net::thread_pool thread_pool_{ 4 };
    net::strand<net::thread_pool::executor_type> strand_{ net::make_strand(
        thread_pool_) };

    std::function<void(DoubaoBinaryPacket)> packet_handler_;
};

} // namespace konodoki
