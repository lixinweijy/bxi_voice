#pragma once

#include "voice_dialog/realtime_ws_client.hpp"
#include <nlohmann/json.hpp>
#include <functional>
#include <string>

namespace konodoki
{

class BaiduRealtimeTransport {
public:
    explicit BaiduRealtimeTransport(nlohmann::json &config_jv);

    void set_message_handler(std::function<void(std::string)> on_message);

    void run();
    void stop();

    void write_json(nlohmann::json const &message);
    void write_text(std::string message);

private:
    void connect(nlohmann::json &config_jv);

    voice_dialog::RealtimeWsClient client_;
    std::function<void(std::string)> message_handler_;
};

} // namespace konodoki
