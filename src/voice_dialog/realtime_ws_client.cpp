#include "realtime_ws_client.hpp"

#include "mbedtls_websocket_client.hpp"

#include <algorithm>
#include <chrono>
#include <cctype>
#include <ng-log/logging.h>
#include <stdexcept>
#include <utility>

namespace konodoki::voice_dialog
{

namespace
{
std::string normalized_tls_version(std::string version)
{
    auto first = version.find_first_not_of(" \t\r\n");
    if (first == std::string::npos) {
        return {};
    }
    auto last = version.find_last_not_of(" \t\r\n");
    version = version.substr(first, last - first + 1);
    std::transform(version.begin(), version.end(), version.begin(),
                   [](unsigned char c) {
                       return static_cast<char>(std::tolower(c));
                   });
    if (version == "default" || version == "latest") {
        return {};
    }
    return version;
}
} // namespace

RealtimeWsClient::RealtimeWsClient(std::string name)
    : name_(std::move(name))
{
}

RealtimeWsClient::~RealtimeWsClient()
{
    stop();
}

void RealtimeWsClient::set_text_handler(TextHandler handler)
{
    std::lock_guard<std::mutex> lock(callback_mtx_);
    text_handler_ = std::move(handler);
}

void RealtimeWsClient::set_binary_handler(BinaryHandler handler)
{
    std::lock_guard<std::mutex> lock(callback_mtx_);
    binary_handler_ = std::move(handler);
}

void RealtimeWsClient::set_tls_config(TlsConfig config)
{
    std::lock_guard<std::mutex> lock(state_mtx_);
    config.version = normalized_tls_version(std::move(config.version));
    tls_config_ = std::move(config);
}

void RealtimeWsClient::connect(std::string url, Headers headers)
{
    bool should_stop = false;
    std::shared_ptr<MbedTlsWebSocketClient> old_mbedtls_ws;
    {
        std::lock_guard<std::mutex> lock(state_mtx_);
        should_stop = started_;
        if (should_stop) {
            old_mbedtls_ws = std::move(mbedtls_ws_);
            connected_.store(false);
            started_ = false;
        }
    }
    if (should_stop) {
        if (old_mbedtls_ws) {
            old_mbedtls_ws->stop();
        }
    }

    std::unique_lock<std::mutex> lock(state_mtx_);
    url_ = std::move(url);
    headers_ = std::move(headers);
    stopping_ = false;
    last_error_.clear();
    start_locked();

    bool const opened = state_cv_.wait_for(lock, std::chrono::seconds(20),
                                           [this]() {
                                               return connected_.load() ||
                                                      !last_error_.empty();
                                           });
    if (!opened || !connected_.load()) {
        auto error = last_error_.empty() ? "timeout" : last_error_;
        throw std::runtime_error(name_ + " WebSocket handshake failed: " +
                                 error);
    }
}

bool RealtimeWsClient::reconnect_if_disconnected()
{
    if (is_connected()) {
        return true;
    }

    std::shared_ptr<MbedTlsWebSocketClient> old_mbedtls_ws;
    {
        std::lock_guard<std::mutex> lock(state_mtx_);
        if (url_.empty()) {
            return false;
        }
        old_mbedtls_ws = std::move(mbedtls_ws_);
        reconnecting_.store(true);
        connected_.store(false);
        started_ = false;
        last_error_.clear();
    }

    if (old_mbedtls_ws) {
        old_mbedtls_ws->stop();
    }

    std::unique_lock<std::mutex> lock(state_mtx_);
    stopping_ = false;
    try {
        start_locked();
    } catch (...) {
        reconnecting_.store(false);
        throw;
    }

    bool const opened = state_cv_.wait_for(lock, std::chrono::seconds(20),
                                           [this]() {
                                               return connected_.load() ||
                                                      !last_error_.empty();
                                           });
    reconnecting_.store(false);
    if (!opened || !connected_.load()) {
        LOG(ERROR) << name_ << " WebSocket 重连失败: "
                   << (last_error_.empty() ? "timeout" : last_error_);
        return false;
    }
    return true;
}

void RealtimeWsClient::run()
{
    std::unique_lock<std::mutex> lock(state_mtx_);
    state_cv_.wait(lock, [this]() { return stopping_; });
}

void RealtimeWsClient::stop()
{
    std::shared_ptr<MbedTlsWebSocketClient> old_mbedtls_ws;
    {
        std::lock_guard<std::mutex> lock(state_mtx_);
        if (stopping_) {
            return;
        }
        stopping_ = true;
        old_mbedtls_ws = std::move(mbedtls_ws_);
        connected_.store(false);
        started_ = false;
    }
    if (old_mbedtls_ws) {
        old_mbedtls_ws->stop();
    }
    state_cv_.notify_all();
}

bool RealtimeWsClient::is_connected() const
{
    return connected_.load();
}

bool RealtimeWsClient::is_reconnecting() const
{
    return reconnecting_.load();
}

void RealtimeWsClient::send_text(std::string message)
{
    if (!is_connected()) {
        return;
    }
    std::shared_ptr<MbedTlsWebSocketClient> mbedtls_ws;
    {
        std::lock_guard<std::mutex> lock(state_mtx_);
        mbedtls_ws = mbedtls_ws_;
    }
    if (!mbedtls_ws) {
        return;
    }
    if (!mbedtls_ws->send_text(message)) {
        LOG(ERROR) << name_ << " WebSocket 文本发送失败";
    }
}

void RealtimeWsClient::send_binary(std::vector<uint8_t> payload)
{
    if (!is_connected()) {
        return;
    }
    std::shared_ptr<MbedTlsWebSocketClient> mbedtls_ws;
    {
        std::lock_guard<std::mutex> lock(state_mtx_);
        mbedtls_ws = mbedtls_ws_;
    }
    if (!mbedtls_ws) {
        return;
    }
    if (!mbedtls_ws->send_binary(payload)) {
        LOG(ERROR) << name_ << " WebSocket 二进制发送失败";
    }
}

void RealtimeWsClient::start_locked()
{
    start_mbedtls_locked();
}

void RealtimeWsClient::start_mbedtls_locked()
{
    auto client = std::make_shared<MbedTlsWebSocketClient>(
        tls_config_.version);
    client->set_text_handler([this](std::string message) {
        TextHandler text_handler;
        {
            std::lock_guard<std::mutex> lock(callback_mtx_);
            text_handler = text_handler_;
        }
        if (text_handler) {
            text_handler(std::move(message));
        }
    });
    client->set_binary_handler([this](std::vector<uint8_t> payload) {
        BinaryHandler binary_handler;
        {
            std::lock_guard<std::mutex> lock(callback_mtx_);
            binary_handler = binary_handler_;
        }
        if (binary_handler) {
            binary_handler(std::move(payload));
        }
    });
    client->set_close_handler([this](std::string reason) {
        handle_mbedtls_close(std::move(reason));
    });
    client->connect(url_, headers_);
    mbedtls_ws_ = std::move(client);
    connected_.store(true);
    started_ = true;
    state_cv_.notify_all();
}

void RealtimeWsClient::handle_mbedtls_close(std::string reason)
{
    connected_.store(false);
    {
        std::lock_guard<std::mutex> lock(state_mtx_);
        if (!stopping_) {
            last_error_ = reason.empty() ? "closed" : std::move(reason);
        }
    }
    state_cv_.notify_all();
}

} // namespace konodoki::voice_dialog
