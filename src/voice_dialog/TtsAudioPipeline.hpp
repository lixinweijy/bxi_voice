#pragma once

#include "AudioPlaybackQueue.hpp"
#include "VoiceDialogConfig.hpp"

#include <atomic>
#include <cstdint>
#include <vector>

namespace konodoki::voice_dialog
{

class TtsAudioPipeline {
public:
    TtsAudioPipeline(VoiceDialogTtsAudioConfig config,
                     AudioPlaybackQueue &playback);

    void handle_audio(std::vector<uint8_t> const &ttsdata);

    // 板载小喇叭补偿：一阶高通 + 高频提升 + 4:1 压缩 + 软限幅（见 .cpp 注释）
    void apply_speaker_compensation(std::vector<AudioDeviceFrameType> &samples);

private:
    VoiceDialogTtsAudioConfig config_;
    AudioPlaybackQueue &playback_;
    float sample_convert_rate_{ 1.0f };
    std::atomic_bool first_packet_logged_{ false };

    // 补偿用滤波器/压缩器状态（跨包保持）
    float hp_a_{ 0.0f }, hp_x1_{ 0.0f }, hp_y1_{ 0.0f };
    float lp_k_{ 0.0f }, lp_z_{ 0.0f };
    float comp_env_{ 0.0f };
};

} // namespace konodoki::voice_dialog
