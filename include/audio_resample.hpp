#pragma once

#include <cstdint>
#include <vector>

namespace konodoki
{

/** Linear-interpolation downsampling of int16 PCM packed in uint8_t buffer. */
std::vector<uint8_t> downsample(float ratio,
                                const std::vector<uint8_t> &ttsdata);

} // namespace konodoki
