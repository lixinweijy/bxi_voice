#pragma once

#include "backends/baidu/baidu_config.hpp"

#include <cstddef>
#include <cstdint>
#include <nlohmann/json.hpp>
#include <string>
#include <vector>

namespace konodoki
{

enum class BaiduEventType {
    Ignored,
    SpeechStarted,
    SpeechStopped,
    TranscriptionCompleted,
    AudioDelta,
    AudioDone,
    ResponseTextDelta,
    ResponseTextDone,
    ResponseDone,
    Error
};

struct BaiduDecodedEvent {
    BaiduEventType type{ BaiduEventType::Ignored };
    std::string text;
    std::vector<uint8_t> audio;
    std::string usage_json;
};

nlohmann::json make_baidu_audio_append_event(int16_t const *pcm,
                                             size_t sample_count);
nlohmann::json make_baidu_session_update_event(BaiduTurnConfig const &config);
BaiduDecodedEvent decode_baidu_event(std::string const &message);

} // namespace konodoki
