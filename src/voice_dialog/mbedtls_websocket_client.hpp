#pragma once

#include "realtime_ws_client.hpp"

#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include <mbedtls/ctr_drbg.h>
#include <mbedtls/entropy.h>
#include <mbedtls/net_sockets.h>
#include <mbedtls/ssl.h>

namespace konodoki::voice_dialog
{

class MbedTlsWebSocketClient {
public:
    using Headers = RealtimeWsClient::Headers;
    using TextHandler = RealtimeWsClient::TextHandler;
    using BinaryHandler = RealtimeWsClient::BinaryHandler;
    using CloseHandler = std::function<void(std::string)>;

    struct UrlParts {
        std::string scheme;
        std::string host;
        std::string port;
        std::string target;
    };

    explicit MbedTlsWebSocketClient(std::string tls_version);
    ~MbedTlsWebSocketClient();

    MbedTlsWebSocketClient(MbedTlsWebSocketClient const &) = delete;
    MbedTlsWebSocketClient &
    operator=(MbedTlsWebSocketClient const &) = delete;

    void set_text_handler(TextHandler handler);
    void set_binary_handler(BinaryHandler handler);
    void set_close_handler(CloseHandler handler);

    void connect(std::string const &url, Headers const &headers);
    void stop();

    bool is_connected() const;
    bool send_text(std::string const &message);
    bool send_binary(std::vector<uint8_t> const &payload);

private:
    void configure_tls_version();
    void tls_handshake(UrlParts const &url);
    void websocket_handshake(UrlParts const &url, Headers const &headers);
    void read_loop();
    bool send_frame(uint8_t opcode, uint8_t const *data, size_t size);
    bool read_exact(uint8_t *data, size_t size);
    bool write_all(uint8_t const *data, size_t size);
    void notify_close(std::string reason);

    std::string tls_version_;
    bool tls_{ false };
    mbedtls_net_context net_{};
    mbedtls_ssl_context ssl_{};
    mbedtls_ssl_config ssl_config_{};
    mbedtls_ctr_drbg_context ctr_drbg_{};
    mbedtls_entropy_context entropy_{};

    std::atomic_bool connected_{ false };
    std::atomic_bool stopping_{ false };
    std::thread read_thread_;
    std::mutex write_mtx_;
    std::mutex callback_mtx_;
    TextHandler text_handler_;
    BinaryHandler binary_handler_;
    CloseHandler close_handler_;
};

} // namespace konodoki::voice_dialog
