#pragma once

#include <nlohmann/json.hpp>

namespace konodoki::voice_dialog
{

using Json = nlohmann::json;
using JsonObject = nlohmann::json;
using JsonArray = nlohmann::json;

inline Json *json_find(Json &obj, char const *key)
{
    if (!obj.is_object()) {
        return nullptr;
    }
    auto it = obj.find(key);
    return it == obj.end() ? nullptr : &(*it);
}

inline Json const *json_find(Json const &obj, char const *key)
{
    if (!obj.is_object()) {
        return nullptr;
    }
    auto it = obj.find(key);
    return it == obj.end() ? nullptr : &(*it);
}

inline std::string json_string(Json const &value)
{
    return value.is_string() ? value.get<std::string>() : std::string{};
}

} // namespace konodoki::voice_dialog

namespace konodoki
{
using Json = voice_dialog::Json;
using JsonObject = voice_dialog::JsonObject;
using JsonArray = voice_dialog::JsonArray;
using voice_dialog::json_find;
using voice_dialog::json_string;
} // namespace konodoki
