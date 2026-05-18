#include "audio_resample.hpp"

#include <algorithm>

namespace konodoki
{

std::vector<uint8_t> downsample(float ratio,
                                const std::vector<uint8_t> &ttsdata)
{
    if (ttsdata.empty() || ratio <= 0.0f)
        return {};

    const int16_t *src = reinterpret_cast<const int16_t *>(ttsdata.data());
    size_t src_samples = ttsdata.size() / sizeof(int16_t);
    if (src_samples == 0)
        return {};

    size_t dst_samples =
        std::max<size_t>(1, static_cast<size_t>(src_samples / ratio));

    std::vector<uint8_t> result(dst_samples * sizeof(int16_t));
    int16_t *dst = reinterpret_cast<int16_t *>(result.data());

    if (src_samples == 1) {
        std::fill(dst, dst + dst_samples, src[0]);
        return result;
    }

    for (size_t i = 0; i < dst_samples; ++i) {
        double pos =
            std::min<double>(static_cast<double>(i) * ratio,
                             static_cast<double>(src_samples - 1));
        size_t idx = static_cast<size_t>(pos);
        size_t next = std::min(idx + 1, src_samples - 1);
        double frac = pos - static_cast<double>(idx);
        dst[i] = static_cast<int16_t>(
            static_cast<double>(src[idx]) +
            (static_cast<double>(src[next]) - src[idx]) * frac);
    }

    return result;
}

} // namespace konodoki
