#include "voice_dialog/realtime_ws_client.hpp"

#include <chrono>
#include <ixwebsocket/IXNetSystem.h>
#include <ixwebsocket/IXSocketTLSOptions.h>
#include <ixwebsocket/IXWebSocketMessageType.h>
#include <ng-log/logging.h>
#include <stdexcept>
#include <utility>

namespace konodoki::voice_dialog
{

namespace
{
void init_ixwebsocket_once()
{
    static std::once_flag once;
    std::call_once(once, []() { ix::initNetSystem(); });
}
} // namespace

RealtimeWsClient::RealtimeWsClient(std::string name)
    : name_(std::move(name))
{
    init_ixwebsocket_once();
    ws_.disableAutomaticReconnection();
    ws_.disablePerMessageDeflate();
    ws_.setHandshakeTimeout(20);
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

void RealtimeWsClient::connect(std::string url, Headers headers)
{
    bool should_stop = false;
    {
        std::lock_guard<std::mutex> lock(state_mtx_);
        should_stop = started_;
    }
    if (should_stop) {
        ws_.stop();
    }

    std::unique_lock<std::mutex> lock(state_mtx_);
    if (started_) {
        connected_.store(false);
        started_ = false;
    }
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

    std::unique_lock<std::mutex> lock(state_mtx_);
    if (url_.empty()) {
        return false;
    }

    reconnecting_.store(true);
    last_error_.clear();
    ws_.stop();
    started_ = false;
    stopping_ = false;
    start_locked();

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
    {
        std::lock_guard<std::mutex> lock(state_mtx_);
        if (stopping_) {
            return;
        }
        stopping_ = true;
    }
    ws_.stop();
    connected_.store(false);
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
    auto info = ws_.sendText(message);
    if (!info.success) {
        LOG(ERROR) << name_ << " WebSocket 文本发送失败";
    }
}

void RealtimeWsClient::send_binary(std::vector<uint8_t> payload)
{
    if (!is_connected()) {
        return;
    }
    std::string data;
    if (!payload.empty()) {
        data.assign(reinterpret_cast<char const *>(payload.data()),
                    payload.size());
    }
    auto info = ws_.sendBinary(data);
    if (!info.success) {
        LOG(ERROR) << name_ << " WebSocket 二进制发送失败";
    }
}

void RealtimeWsClient::start_locked()
{
    configure_socket_locked();
    started_ = true;
    ws_.start();
}

void RealtimeWsClient::configure_socket_locked()
{
    ws_.setUrl(url_);
    ix::WebSocketHttpHeaders ix_headers;
    for (auto const &kv : headers_) {
        ix_headers[kv.first] = kv.second;
    }
    ws_.setExtraHeaders(ix_headers);

    ix::SocketTLSOptions tls_options;
    tls_options.caFile = "NONE";
    tls_options.disable_hostname_validation = true;
    ws_.setTLSOptions(tls_options);

    ws_.setOnMessageCallback([this](ix::WebSocketMessagePtr const &msg) {
        handle_message(msg);
    });
}

void RealtimeWsClient::handle_message(ix::WebSocketMessagePtr const &msg)
{
    if (!msg) {
        return;
    }

    switch (msg->type) {
    case ix::WebSocketMessageType::Open:
        connected_.store(true);
        {
            std::lock_guard<std::mutex> lock(state_mtx_);
            last_error_.clear();
        }
        state_cv_.notify_all();
        return;
    case ix::WebSocketMessageType::Close:
        connected_.store(false);
        {
            std::lock_guard<std::mutex> lock(state_mtx_);
            if (!stopping_) {
                last_error_ = msg->closeInfo.reason.empty() ?
                                  "closed" :
                                  msg->closeInfo.reason;
            }
        }
        state_cv_.notify_all();
        return;
    case ix::WebSocketMessageType::Error:
        connected_.store(false);
        {
            std::lock_guard<std::mutex> lock(state_mtx_);
            last_error_ = msg->errorInfo.reason.empty() ?
                              "transport error" :
                              msg->errorInfo.reason;
        }
        LOG(ERROR) << name_ << " WebSocket 错误: " << last_error_;
        state_cv_.notify_all();
        return;
    case ix::WebSocketMessageType::Message:
        break;
    default:
        return;
    }

    TextHandler text_handler;
    BinaryHandler binary_handler;
    {
        std::lock_guard<std::mutex> lock(callback_mtx_);
        text_handler = text_handler_;
        binary_handler = binary_handler_;
    }

    if (msg->binary) {
        if (binary_handler) {
            std::vector<uint8_t> payload(msg->str.begin(), msg->str.end());
            binary_handler(std::move(payload));
        }
    } else if (text_handler) {
        text_handler(msg->str);
    }
}

} // namespace konodoki::voice_dialog
