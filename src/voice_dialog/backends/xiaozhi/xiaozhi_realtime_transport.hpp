#pragma once

#include "backends/xiaozhi/xiaozhi_config.hpp"
#include <nlohmann/json.hpp>
#include "realtime_ws_client.hpp"
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace konodoki
{

class XiaozhiRealtimeTransport {
public:
    using StatusHandler = std::function<void(std::string)>;
    using WaitForUserHandler = std::function<void()>;

    explicit XiaozhiRealtimeTransport(XiaozhiConnectionConfig config);

    void set_text_message_handler(
        std::function<void(std::string)> on_message);
    void set_binary_message_handler(
        std::function<void(std::vector<uint8_t>)> on_message);
    void set_status_handler(StatusHandler on_status);
    void set_wait_for_user_handler(WaitForUserHandler on_wait);

    void connect();
    void run();
    void stop();

    void write_json(nlohmann::json const &message);
    void write_text(std::string message);
    void write_binary(std::vector<uint8_t> payload);

    std::string const &device_id() const noexcept;
    std::string const &client_id() const noexcept;

private:
    XiaozhiConnectionConfig config_;
    voice_dialog::RealtimeWsClient client_;

    std::string device_id_;
    std::string client_id_;
    StatusHandler status_handler_;
    WaitForUserHandler wait_for_user_handler_;
    std::function<void(std::string)> text_message_handler_;
    std::function<void(std::vector<uint8_t>)> binary_message_handler_;
};

} // namespace konodoki
