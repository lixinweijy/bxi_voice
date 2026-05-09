#pragma once

#include <boost/asio.hpp>
#include <boost/beast.hpp>
#include <boost/beast/core.hpp>
#include <boost/beast/ssl.hpp>
#include <boost/beast/websocket.hpp>
#include <boost/beast/websocket/ssl.hpp>
#include <boost/json.hpp>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace konodoki
{

namespace beast = boost::beast;
namespace websocket = beast::websocket;
namespace net = boost::asio;
namespace ssl = net::ssl;
using tcp = net::ip::tcp;

class XiaozhiRealtimeTransport {
public:
    explicit XiaozhiRealtimeTransport(boost::json::value &config_jv);

    void set_text_message_handler(
        std::function<void(std::string)> on_message);
    void set_binary_message_handler(
        std::function<void(std::vector<uint8_t>)> on_message);

    void run();
    void stop();

    void write_json(boost::json::value const &message);
    void write_text(std::string message);
    void write_binary(std::vector<uint8_t> payload);

    std::string const &device_id() const noexcept;
    std::string const &client_id() const noexcept;

private:
    void connect(boost::json::value &config_jv);
    void read_loop();
    void read_loop_plain();
    void read_loop_ssl();

    net::io_context ioc_;
    ssl::context ctx_;
    std::unique_ptr<websocket::stream<beast::tcp_stream>> plain_ws_;
    std::unique_ptr<websocket::stream<beast::ssl_stream<beast::tcp_stream>>>
        ssl_ws_;
    beast::flat_buffer buffer_;
    net::thread_pool thread_pool_{ 4 };
    net::strand<net::thread_pool::executor_type> strand_{ net::make_strand(
        thread_pool_) };

    std::string device_id_;
    std::string client_id_;
    std::function<void(std::string)> text_message_handler_;
    std::function<void(std::vector<uint8_t>)> binary_message_handler_;
};

} // namespace konodoki
