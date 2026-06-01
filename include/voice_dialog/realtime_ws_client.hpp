#pragma once

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <map>
#include <mutex>
#include <string>
#include <vector>

#include <ixwebsocket/IXWebSocket.h>

namespace konodoki::voice_dialog
{

class RealtimeWsClient {
public:
    using Headers = std::map<std::string, std::string>;
    using TextHandler = std::function<void(std::string)>;
    using BinaryHandler = std::function<void(std::vector<uint8_t>)>;

    explicit RealtimeWsClient(std::string name);
    ~RealtimeWsClient();

    void set_text_handler(TextHandler handler);
    void set_binary_handler(BinaryHandler handler);

    void connect(std::string url, Headers headers = {});
    bool reconnect_if_disconnected();
    void run();
    void stop();

    bool is_connected() const;
    bool is_reconnecting() const;

    void send_text(std::string message);
    void send_binary(std::vector<uint8_t> payload);

private:
    void start_locked();
    void configure_socket_locked();
    void handle_message(ix::WebSocketMessagePtr const &msg);

    std::string name_;
    std::string url_;
    Headers headers_;
    ix::WebSocket ws_;

    mutable std::mutex state_mtx_;
    std::condition_variable state_cv_;
    std::atomic_bool connected_{ false };
    std::atomic_bool reconnecting_{ false };
    bool stopping_{ false };
    bool started_{ false };
    std::string last_error_;

    std::mutex callback_mtx_;
    TextHandler text_handler_;
    BinaryHandler binary_handler_;
};

} // namespace konodoki::voice_dialog

namespace konodoki
{
using RealtimeWsClient = voice_dialog::RealtimeWsClient;
}
