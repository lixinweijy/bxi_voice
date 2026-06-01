#pragma once

#include "backends/baidu/baidu_config.hpp"
#include "realtime_ws_client.hpp"
#include <nlohmann/json.hpp>
#include <functional>
#include <string>

namespace konodoki
{

class BaiduRealtimeTransport {
public:
    explicit BaiduRealtimeTransport(BaiduConnectionConfig config);

    void set_message_handler(std::function<void(std::string)> on_message);

    void connect();
    void run();
    void stop();

    void write_json(nlohmann::json const &message);
    void write_text(std::string message);

private:
    BaiduConnectionConfig config_;
    voice_dialog::RealtimeWsClient client_;
    std::function<void(std::string)> message_handler_;
};

} // namespace konodoki
