#pragma once

#include "AudioPlaybackQueue.hpp"
#include "VoiceDialogConfig.hpp"

#include <cstdint>
#include <vector>

namespace konodoki::voice_dialog
{

class TtsAudioPipeline {
public:
    TtsAudioPipeline(VoiceDialogTtsAudioConfig config,
                     AudioPlaybackQueue &playback);

    void handle_audio(std::vector<uint8_t> const &ttsdata);

private:
    VoiceDialogTtsAudioConfig config_;
    AudioPlaybackQueue &playback_;
    float sample_convert_rate_{ 1.0f };
};

} // namespace konodoki::voice_dialog
