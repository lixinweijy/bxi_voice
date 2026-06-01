#pragma once

#include <memory>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <typeindex>
#include <utility>

namespace konodoki::voice_dialog
{

class VoiceBackendConfigValue {
public:
    VoiceBackendConfigValue() = default;

    template <typename T>
    static VoiceBackendConfigValue from(T value)
    {
        using Value = std::decay_t<T>;
        VoiceBackendConfigValue config;
        config.type_ = std::type_index(typeid(Value));
        config.value_ = std::make_shared<Value>(std::move(value));
        return config;
    }

    bool empty() const
    {
        return value_ == nullptr;
    }

    template <typename T>
    bool is() const
    {
        using Value = std::decay_t<T>;
        return type_ == std::type_index(typeid(Value));
    }

    template <typename T>
    T const &get(std::string const &description) const
    {
        using Value = std::decay_t<T>;
        if (!is<Value>() || !value_) {
            throw std::runtime_error(description + " config type mismatch");
        }
        return *static_cast<Value const *>(value_.get());
    }

private:
    std::shared_ptr<void const> value_;
    std::type_index type_{ typeid(void) };
};

struct VoiceBackendConnectionConfig {
    std::string backend_id;
    std::string config_file_path;
    std::string config_dir;
    VoiceBackendConfigValue data;

    template <typename T>
    T const &get() const
    {
        return data.get<T>(backend_id + " connection");
    }
};

struct VoiceBackendTurnConfig {
    VoiceBackendConfigValue data;

    template <typename T>
    T const &get(std::string const &backend_id) const
    {
        return data.get<T>(backend_id + " turn");
    }
};

} // namespace konodoki::voice_dialog

namespace konodoki
{
using VoiceBackendConnectionConfig =
    voice_dialog::VoiceBackendConnectionConfig;
using VoiceBackendTurnConfig = voice_dialog::VoiceBackendTurnConfig;
} // namespace konodoki
