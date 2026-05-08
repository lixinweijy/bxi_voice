#include "audio_resample.hpp"

#include <smmintrin.h>

namespace konodoki
{

std::vector<uint8_t> downsample(float ratio,
                                const std::vector<uint8_t> &ttsdata)
{
    if (ttsdata.empty())
        return {};

    const int16_t *src = reinterpret_cast<const int16_t *>(ttsdata.data());
    size_t src_samples = ttsdata.size() / sizeof(int16_t);
    size_t dst_samples = static_cast<size_t>(src_samples / ratio);

    std::vector<uint8_t> result(dst_samples * sizeof(int16_t));
    int16_t *dst = reinterpret_cast<int16_t *>(result.data());

    const uint32_t ratio_fixed = static_cast<uint32_t>(ratio * 65536.0f);
    uint32_t pos_fixed = 0;

    size_t i = 0;
    for (; i + 3 < dst_samples; i += 4) {
        uint32_t p0 = pos_fixed;
        uint32_t p1 = p0 + ratio_fixed;
        uint32_t p2 = p1 + ratio_fixed;
        uint32_t p3 = p2 + ratio_fixed;
        pos_fixed = p3 + ratio_fixed;

        int32_t y0_0 = src[p0 >> 16], y1_0 = src[(p0 >> 16) + 1];
        int32_t y0_1 = src[p1 >> 16], y1_1 = src[(p1 >> 16) + 1];
        int32_t y0_2 = src[p2 >> 16], y1_2 = src[(p2 >> 16) + 1];
        int32_t y0_3 = src[p3 >> 16], y1_3 = src[(p3 >> 16) + 1];

        __m128i v_y0 = _mm_setr_epi32(y0_0, y0_1, y0_2, y0_3);
        __m128i v_y1 = _mm_setr_epi32(y1_0, y1_1, y1_2, y1_3);
        __m128i v_frac =
            _mm_setr_epi32(p0 & 0xFFFF, p1 & 0xFFFF, p2 & 0xFFFF, p3 & 0xFFFF);

        __m128i v_diff = _mm_sub_epi32(v_y1, v_y0);

        __m128i tmp1 = _mm_mul_epu32(v_diff, v_frac);
        __m128i tmp2 =
            _mm_mul_epu32(_mm_srli_si128(v_diff, 4), _mm_srli_si128(v_frac, 4));
        __m128i v_mul = _mm_unpacklo_epi32(
            _mm_shuffle_epi32(tmp1, _MM_SHUFFLE(0, 0, 2, 0)),
            _mm_shuffle_epi32(tmp2, _MM_SHUFFLE(0, 0, 2, 0)));

        __m128i v_res = _mm_add_epi32(v_y0, _mm_srai_epi32(v_mul, 16));

        __m128i v_packed = _mm_packs_epi32(v_res, v_res);
        _mm_storel_epi64(reinterpret_cast<__m128i *>(&dst[i]), v_packed);
    }

    for (; i < dst_samples; ++i) {
        uint32_t idx = pos_fixed >> 16;
        if (idx + 1 < src_samples) {
            int32_t y0 = src[idx];
            dst[i] = static_cast<int16_t>(
                y0 +
                (((src[idx + 1] - y0) * (int32_t)(pos_fixed & 0xFFFF)) >> 16));
        } else {
            dst[i] = src[idx];
        }
        pos_fixed += ratio_fixed;
    }

    return result;
}

} // namespace konodoki
