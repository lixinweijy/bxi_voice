#pragma once

#include "backends/doubao/doubao_config.hpp"

#include <nlohmann/json.hpp>

namespace konodoki
{

std::string make_doubao_config_robot_key(nlohmann::json const &config);
std::string make_doubao_config_access_key(nlohmann::json const &config);
DoubaoConfig read_doubao_config(nlohmann::json const &config);
DoubaoTurnConfig read_doubao_turn_config(nlohmann::json const &session_json);

} // namespace konodoki
