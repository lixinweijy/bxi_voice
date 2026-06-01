#include "voice_dialog/backends/doubao/doubao_ws_transport.hpp"

#include <iostream>
#include <ng-log/logging.h>
#include <stdexcept>
#include <utility>

namespace konodoki
{

DoubaoWsTransport::DoubaoWsTransport(DoubaoConnectConfig config)
    : config_(std::move(config))
    , client_("豆包")
{
    client_.set_binary_handler([this](std::vector<uint8_t> payload) {
        auto packet = parse_doubao_packet(payload);
        if (packet_handler_) {
            packet_handler_(std::move(packet));
        }
    });

    try {
        connect_websocket();
    } catch (std::exception const &e) {
        LOG(ERROR) << "握手失败，错误信息: " << e.what();
    }
}

void DoubaoWsTransport::set_packet_handler(
    std::function<void(DoubaoBinaryPacket)> on_packet_on_strand)
{
    packet_handler_ = std::move(on_packet_on_strand);
}

void DoubaoWsTransport::run()
{
    client_.run();
}

void DoubaoWsTransport::stop()
{
    stopped_.store(true);
    client_.stop();
}

void DoubaoWsTransport::write_sync(const std::vector<uint8_t> &bytes)
{
    if (stopped_.load() || client_.is_reconnecting() ||
        !client_.is_connected()) {
        return;
    }
    client_.send_binary(bytes);
}

void DoubaoWsTransport::write_async(std::vector<uint8_t> bytes)
{
    write_sync(bytes);
}

bool DoubaoWsTransport::reconnect_if_disconnected()
{
    if (stopped_.load() || client_.is_connected()) {
        return false;
    }

    std::unique_lock<std::mutex> lock(reconnect_mtx_, std::try_to_lock);
    if (!lock.owns_lock() || client_.is_connected()) {
        return false;
    }
    try {
        connect_websocket();
        return client_.is_connected();
    } catch (std::exception const &e) {
        LOG(ERROR) << "豆包 WebSocket 重连失败: " << e.what();
        return false;
    }
}

bool DoubaoWsTransport::is_connected() const
{
    return client_.is_connected();
}

bool DoubaoWsTransport::is_reconnecting() const
{
    return client_.is_reconnecting();
}

void DoubaoWsTransport::connect_websocket()
{
    if (config_.scheme != "ws" && config_.scheme != "wss") {
        throw std::runtime_error("unsupported doubao websocket scheme: " +
                                 config_.scheme);
    }

    auto headers_json = config_.make_headers();
    voice_dialog::RealtimeWsClient::Headers headers;
    headers["User-Agent"] = "bxi-voice";
    if (headers_json.is_object()) {
        for (auto const &item : headers_json.items()) {
            if (item.value().is_string()) {
                headers[item.key()] = item.value().get<std::string>();
            }
        }
    }

    client_.connect(websocket_url(), std::move(headers));
}

std::string DoubaoWsTransport::websocket_url() const
{
    return config_.scheme + "://" + config_.host + ":" + config_.port +
           config_.target;
}

} // namespace konodoki
