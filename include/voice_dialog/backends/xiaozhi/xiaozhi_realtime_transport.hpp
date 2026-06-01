#pragma once

#include <nlohmann/json.hpp>
#include "voice_dialog/realtime_ws_client.hpp"
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace konodoki
{

class XiaozhiRealtimeTransport {
public:
    explicit XiaozhiRealtimeTransport(nlohmann::json &config_jv);

    void set_text_message_handler(
        std::function<void(std::string)> on_message);
    void set_binary_message_handler(
        std::function<void(std::vector<uint8_t>)> on_message);

    void run();
    void stop();

    void write_json(nlohmann::json const &message);
    void write_text(std::string message);
    void write_binary(std::vector<uint8_t> payload);

    std::string const &device_id() const noexcept;
    std::string const &client_id() const noexcept;

private:
    void connect(nlohmann::json &config_jv);

    voice_dialog::RealtimeWsClient client_;

    std::string device_id_;
    std::string client_id_;
    std::function<void(std::string)> text_message_handler_;
    std::function<void(std::vector<uint8_t>)> binary_message_handler_;
};

} // namespace konodoki
