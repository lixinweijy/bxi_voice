#pragma once

#include "voice_dialog/backends/doubao/doubao_config.hpp"
#include "voice_dialog/backends/doubao/doubao_protocol.hpp"
#include "voice_dialog/realtime_ws_client.hpp"
#include <atomic>
#include <functional>
#include <mutex>
#include <string>
#include <vector>

namespace konodoki
{

/** WebSocket 传输：支持 ws/wss，读写二进制帧，上行交给回调解析后的 DoubaoBinaryPacket。 */
class DoubaoWsTransport {
public:
    explicit DoubaoWsTransport(DoubaoConnectConfig config);

    void set_packet_handler(
        std::function<void(DoubaoBinaryPacket)> on_packet_on_strand);

    void run();
    void stop();

    void write_sync(const std::vector<uint8_t> &bytes);
    void write_async(std::vector<uint8_t> bytes);
    bool reconnect_if_disconnected();
    bool is_connected() const;
    bool is_reconnecting() const;

private:
    void connect_websocket();
    std::string websocket_url() const;

    std::atomic_bool stopped_{ false };
    DoubaoConnectConfig config_;
    mutable std::mutex reconnect_mtx_;
    voice_dialog::RealtimeWsClient client_;

    std::function<void(DoubaoBinaryPacket)> packet_handler_;
};

} // namespace konodoki
