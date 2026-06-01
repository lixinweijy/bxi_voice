#pragma once

#include <cstddef>
#include <string>

namespace konodoki
{

struct BaiduSessionState {
    void reset_turn()
    {
        response_text_buffer.clear();
        last_response_text.clear();
        response_text_delivered = false;
    }

    std::string usage_report;
    std::string response_text_buffer;
    std::string last_response_text;
    bool response_text_delivered{ false };
    size_t uploaded_audio_frames{};
};

} // namespace konodoki
