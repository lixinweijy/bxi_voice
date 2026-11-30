#include "TtsAudioPipeline.hpp"

#include "audio_resample.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <ng-log/logging.h>
#include <utility>

namespace konodoki::voice_dialog
{

namespace
{
// 板载 ES8388 speaker 通路对 600 Hz 以下几乎无响应，而语音能量集中在该频段，
// 现象就是「1 kHz 提示音听得到、TTS 人声听不到」。这里做轻量补偿：
//   一阶高通 250 Hz（去掉推不动的低频，腾出动态范围）
//   → 1.5 kHz 以上 +8 dB（提升清晰度）
//   → 4:1 压缩 + 12 dB 补偿增益（抬高 RMS 而不削波）
//   → tanh 软限幅保护
// 如需关闭：git checkout -- src/voice_dialog/TtsAudioPipeline.{hpp,cpp}
constexpr float kHpCutoffHz = 250.0f;
constexpr float kShelfCutoffHz = 1500.0f;
constexpr float kShelfGain = 2.51f;      // +8 dB
constexpr float kCompThreshold = 0.05f;  // 归一化幅度阈值
constexpr float kCompRatioExp = 0.75f;   // 4:1
constexpr float kMakeupGain = 6.0f;     // +15.6 dB
constexpr float kLimit = 0.95f;
constexpr float kAtk = 0.9876f;          // ~5 ms 攻击
constexpr float kRel = 0.99948f;         // ~120 ms 释放
} // namespace


TtsAudioPipeline::TtsAudioPipeline(VoiceDialogTtsAudioConfig config,
                                   AudioPlaybackQueue &playback)
    : config_(std::move(config))
    , playback_(playback)
    , sample_convert_rate_(static_cast<float>(config_.sample_rate) /
                           kVoiceDialogPcmSampleRate)
{
    // 补偿滤波器系数（运行在重采样后的 16 kHz 上）
    constexpr float sr = static_cast<float>(kVoiceDialogPcmSampleRate);
    hp_a_ = 1.0f / (1.0f + 2.0f * 3.14159265f * kHpCutoffHz / sr);
    lp_k_ = 1.0f - std::exp(-2.0f * 3.14159265f * kShelfCutoffHz / sr);
}

void TtsAudioPipeline::handle_audio(std::vector<uint8_t> const &ttsdata)
{
    if (ttsdata.empty())
        return;

    constexpr size_t sample_bytes = sizeof(AudioDeviceFrameType);
    size_t frame_bytes = sample_bytes * config_.channels;
    size_t aligned_bytes = ttsdata.size() - (ttsdata.size() % frame_bytes);
    if (aligned_bytes == 0) {
        LOG(WARNING) << "丢弃长度非法的 TTS 音频包: " << ttsdata.size()
                     << " bytes";
        return;
    }

    std::vector<uint8_t> trimmed;
    auto const *source = &ttsdata;
    if (aligned_bytes != ttsdata.size()) {
        LOG(WARNING) << "TTS 音频包长度不是 PCM16 帧对齐，丢弃尾部 "
                     << (ttsdata.size() - aligned_bytes) << " bytes";
        trimmed.assign(ttsdata.begin(), ttsdata.begin() + aligned_bytes);
        source = &trimmed;
    }

    std::vector<uint8_t> tts_16k;
    if (config_.sample_rate == kVoiceDialogPcmSampleRate) {
        tts_16k = *source;
    } else {
        tts_16k = downsample(sample_convert_rate_, *source);
    }

    if (tts_16k.empty())
        return;
    if (tts_16k.size() % sample_bytes != 0)
        tts_16k.resize(tts_16k.size() - (tts_16k.size() % sample_bytes));

    std::vector<AudioDeviceFrameType> buffer;
    buffer.resize(tts_16k.size() / sample_bytes);
    memcpy(buffer.data(), tts_16k.data(), tts_16k.size());
    if (!first_packet_logged_.exchange(true)) {
        int peak = 0;
        uint64_t abs_sum = 0;
        for (auto sample : buffer) {
            const int magnitude = std::abs(static_cast<int>(sample));
            peak = std::max(peak, magnitude);
            abs_sum += static_cast<uint64_t>(magnitude);
        }
        LOG(INFO) << "收到首包 TTS PCM: input_bytes=" << ttsdata.size()
                  << ", output_samples=" << buffer.size()
                  << ", peak=" << peak
                  << ", avg_abs=" << (abs_sum / buffer.size());
    }
    apply_speaker_compensation(buffer);
    playback_.enqueue(std::move(buffer));
}


void TtsAudioPipeline::apply_speaker_compensation(std::vector<AudioDeviceFrameType> &samples)
{
    if (hp_a_ == 0.0f) {
        return;
    }
    for (auto &sample : samples) {
        const float x = static_cast<float>(sample) / 32768.0f;
        const float y = hp_a_ * (hp_y1_ + x - hp_x1_);
        hp_x1_ = x;
        hp_y1_ = y;

        lp_z_ += lp_k_ * (y - lp_z_);
        const float high = y - lp_z_;
        const float s = lp_z_ + high * kShelfGain;

        const float mag = std::fabs(s);
        comp_env_ = mag > comp_env_ ? (kAtk * comp_env_ + (1.0f - kAtk) * mag)
                                    : (kRel * comp_env_ + (1.0f - kRel) * mag);
        float gain = 1.0f;
        if (comp_env_ > kCompThreshold) {
            gain = std::pow(kCompThreshold / comp_env_, kCompRatioExp);
        }
        float o = s * gain * kMakeupGain;
        o = std::tanh(o / kLimit) * kLimit;

        int v = static_cast<int>(o * 32767.0f);
        v = std::max(-32768, std::min(32767, v));
        sample = static_cast<AudioDeviceFrameType>(v);
    }
}

} // namespace konodoki::voice_dialog
