#pragma once

#include <boost/asio.hpp>
#include <boost/beast.hpp>
#include <boost/beast/core.hpp>
#include <boost/beast/ssl.hpp>
#include <boost/beast/websocket.hpp>
#include <boost/beast/websocket/ssl.hpp>
#include <boost/json.hpp>
#include <functional>
#include <string>

namespace konodoki
{

namespace beast = boost::beast;
namespace websocket = beast::websocket;
namespace net = boost::asio;
namespace ssl = net::ssl;
using tcp = net::ip::tcp;

class BaiduRealtimeTransport {
public:
    explicit BaiduRealtimeTransport(boost::json::value &config_jv);

    void set_message_handler(std::function<void(std::string)> on_message);

    void run();
    void stop();

    void write_json(boost::json::value const &message);
    void write_text(std::string message);

private:
    void connect(boost::json::value &config_jv);
    void read_loop();

    net::io_context ioc_;
    ssl::context ctx_;
    websocket::stream<beast::ssl_stream<beast::tcp_stream>> ws_;
    beast::flat_buffer buffer_;
    net::thread_pool thread_pool_{ 4 };
    net::strand<net::thread_pool::executor_type> strand_{ net::make_strand(
        thread_pool_) };

    std::function<void(std::string)> message_handler_;
};

} // namespace konodoki
