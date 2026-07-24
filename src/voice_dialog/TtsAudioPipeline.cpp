#include "TtsAudioPipeline.hpp"

#include "audio_resample.hpp"

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <ng-log/logging.h>
#include <utility>

namespace konodoki::voice_dialog
{

TtsAudioPipeline::TtsAudioPipeline(VoiceDialogTtsAudioConfig config,
                                   AudioPlaybackQueue &playback)
    : config_(std::move(config))
    , playback_(playback)
    , sample_convert_rate_(static_cast<float>(config_.sample_rate) /
                           kVoiceDialogPcmSampleRate)
{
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
    playback_.enqueue(std::move(buffer));
}

} // namespace konodoki::voice_dialog
