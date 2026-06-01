#pragma once

#include "backends/baidu/baidu_config.hpp"

#include <nlohmann/json.hpp>

namespace konodoki
{

BaiduConnectionConfig
read_baidu_connection_config(nlohmann::json const &connection_json);

BaiduTurnConfig read_baidu_turn_config(nlohmann::json const &session_json);

} // namespace konodoki
