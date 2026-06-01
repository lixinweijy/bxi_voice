#pragma once

#include "backends/xiaozhi/xiaozhi_config.hpp"

#include <cstddef>
#include <cstdint>
#include <vector>

namespace konodoki
{

class XiaozhiOpusCodec {
public:
    explicit XiaozhiOpusCodec(XiaozhiProtocolConfig const &config);
    ~XiaozhiOpusCodec();

    XiaozhiOpusCodec(XiaozhiOpusCodec const &) = delete;
    XiaozhiOpusCodec &operator=(XiaozhiOpusCodec const &) = delete;

    std::vector<std::vector<uint8_t>> encode_pcm(int16_t const *pcm,
                                                 size_t sample_count);
    std::vector<uint8_t> decode_to_pcm_bytes(std::vector<uint8_t> const &payload);
    void configure_server_audio(int server_sample_rate, int server_channels);
    void clear_encode_buffer();

private:
    void init_encoder(XiaozhiProtocolConfig const &config);
    void init_decoder(int sample_rate, int channels);

    void *encoder_{ nullptr };
    void *decoder_{ nullptr };
    std::vector<int16_t> encode_buffer_;
    int encode_sample_rate_{ 16000 };
    int encode_channels_{ 1 };
    int frame_duration_ms_{ 60 };
    int frame_samples_{ 960 };
    int decode_sample_rate_{ 24000 };
    int decode_channels_{ 1 };
    int decode_max_frame_samples_{ 2880 };
};

} // namespace konodoki
