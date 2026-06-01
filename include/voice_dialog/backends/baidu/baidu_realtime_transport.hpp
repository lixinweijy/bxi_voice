#pragma once

#include "voice_dialog/realtime_ws_client.hpp"
#include "voice_dialog/json.hpp"
#include <functional>
#include <string>

namespace konodoki
{

class BaiduRealtimeTransport {
public:
    explicit BaiduRealtimeTransport(Json &config_jv);

    void set_message_handler(std::function<void(std::string)> on_message);

    void run();
    void stop();

    void write_json(Json const &message);
    void write_text(std::string message);

private:
    void connect(Json &config_jv);

    RealtimeWsClient client_;
    std::function<void(std::string)> message_handler_;
};

} // namespace konodoki
