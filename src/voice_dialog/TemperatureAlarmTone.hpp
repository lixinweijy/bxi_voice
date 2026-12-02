#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace konodoki::voice_dialog {

inline std::vector<int16_t> make_temperature_alarm_tone()
{
    constexpr int sample_rate = 16000;
    constexpr int tone_samples = sample_rate * 180 / 1000;
    constexpr int gap_samples = sample_rate * 120 / 1000;
    constexpr int fade_samples = sample_rate * 5 / 1000;
    constexpr double two_pi = 6.283185307179586;
    std::vector<int16_t> samples(3 * tone_samples + 2 * gap_samples, 0);
    for (int beep = 0; beep < 3; ++beep) {
        for (int i = 0; i < tone_samples; ++i) {
            // A short fade avoids clicks at the tone boundaries.
            const double envelope = std::min({1.0,
                static_cast<double>(i) / fade_samples,
                static_cast<double>(tone_samples - 1 - i) / fade_samples});
            samples[beep * (tone_samples + gap_samples) + i] =
                static_cast<int16_t>(32767 * 0.15 * envelope *
                    std::sin(two_pi * 1000 * i / sample_rate));
        }
    }
    return samples;
}

} // namespace konodoki::voice_dialog
