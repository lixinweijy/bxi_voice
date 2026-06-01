#pragma once

#include "backends/xiaozhi/xiaozhi_config.hpp"

#include <nlohmann/json.hpp>

namespace konodoki
{

XiaozhiBackendConnectionConfig
read_xiaozhi_backend_connection_config(nlohmann::json const &connection_json,
                                       nlohmann::json const &session_json);

XiaozhiTurnConfig
read_xiaozhi_turn_config(nlohmann::json const &session_json);

} // namespace konodoki
