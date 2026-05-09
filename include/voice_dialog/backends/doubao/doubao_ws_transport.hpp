#pragma once

#include "voice_dialog/backends/doubao/doubao_protocol.hpp"
#include <boost/asio.hpp>
#include <boost/beast.hpp>
#include <boost/beast/core.hpp>
#include <boost/beast/ssl.hpp>
#include <boost/beast/websocket.hpp>
#include <boost/beast/websocket/ssl.hpp>
#include <boost/json.hpp>
#include <functional>
#include <vector>

namespace konodoki
{

namespace beast = boost::beast;
namespace websocket = beast::websocket;
namespace net = boost::asio;
namespace ssl = net::ssl;
using tcp = net::ip::tcp;

/** TLS WebSocket 传输：连接、读写二进制帧，上行交给回调解析后的 DoubaoBinaryPacket。 */
class DoubaoWsTransport {
public:
    explicit DoubaoWsTransport(boost::json::value &config_jv);

    void set_packet_handler(
        std::function<void(DoubaoBinaryPacket)> on_packet_on_strand);

    void run();
    void stop();

    void write_sync(const std::vector<uint8_t> &bytes);
    void write_async(std::vector<uint8_t> bytes);

    net::io_context &ioc() { return ioc_; }

private:
    void read_loop();

    net::io_context ioc_;
    ssl::context ctx_;
    websocket::stream<beast::ssl_stream<beast::tcp_stream>> ws_;
    beast::flat_buffer buffer_;
    net::thread_pool thread_pool_{ 4 };
    net::strand<net::thread_pool::executor_type> strand_{ net::make_strand(
        thread_pool_) };

    std::function<void(DoubaoBinaryPacket)> packet_handler_;
};

} // namespace konodoki
