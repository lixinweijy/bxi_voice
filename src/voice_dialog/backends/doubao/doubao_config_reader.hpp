#pragma once

#include "backends/doubao/doubao_config.hpp"

#include <nlohmann/json.hpp>

namespace konodoki
{

DoubaoConfig read_doubao_config(nlohmann::json const &config);
DoubaoTurnConfig read_doubao_turn_config(nlohmann::json const &session_json);

} // namespace konodoki
