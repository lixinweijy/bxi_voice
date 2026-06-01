#include "XiaozhiOpusCodec.hpp"

#include <cstring>
#include <ng-log/logging.h>
#include <opus/opus.h>
#include <stdexcept>
#include <utility>

namespace konodoki
{

namespace
{
constexpr int kPublicPcmSampleRate = 16000;
constexpr int kPublicPcmChannels = 1;
constexpr int kMaxOpusPacketBytes = 4000;
}

XiaozhiOpusCodec::XiaozhiOpusCodec(XiaozhiProtocolConfig const &config)
{
    init_encoder(config);
    init_decoder(config.tts_sample_rate, 1);
}

XiaozhiOpusCodec::~XiaozhiOpusCodec()
{
    if (encoder_) {
        opus_encoder_destroy(static_cast<OpusEncoder *>(encoder_));
        encoder_ = nullptr;
    }
    if (decoder_) {
        opus_decoder_destroy(static_cast<OpusDecoder *>(decoder_));
        decoder_ = nullptr;
    }
}

std::vector<std::vector<uint8_t>>
XiaozhiOpusCodec::encode_pcm(int16_t const *pcm, size_t sample_count)
{
    std::vector<std::vector<uint8_t>> packets;
    if (!encoder_ || !pcm || sample_count == 0)
        return packets;

    encode_buffer_.insert(encode_buffer_.end(), pcm, pcm + sample_count);
    while (encode_buffer_.size() >= static_cast<size_t>(frame_samples_)) {
        std::vector<uint8_t> packet(kMaxOpusPacketBytes);
        int encoded_bytes =
            opus_encode(static_cast<OpusEncoder *>(encoder_),
                        encode_buffer_.data(), frame_samples_, packet.data(),
                        static_cast<int>(packet.size()));
        encode_buffer_.erase(encode_buffer_.begin(),
                             encode_buffer_.begin() + frame_samples_);
        if (encoded_bytes < 0) {
            LOG(ERROR) << "[小智] OPUS 编码失败: "
                       << opus_strerror(encoded_bytes);
            continue;
        }

        packet.resize(static_cast<size_t>(encoded_bytes));
        packets.push_back(std::move(packet));
    }
    return packets;
}

std::vector<uint8_t>
XiaozhiOpusCodec::decode_to_pcm_bytes(std::vector<uint8_t> const &payload)
{
    if (!decoder_ || payload.empty())
        return {};

    std::vector<int16_t> pcm(static_cast<size_t>(
        decode_max_frame_samples_ * decode_channels_));
    int decoded_samples =
        opus_decode(static_cast<OpusDecoder *>(decoder_), payload.data(),
                    static_cast<int>(payload.size()), pcm.data(),
                    decode_max_frame_samples_, 0);
    if (decoded_samples < 0) {
        LOG(ERROR) << "[小智] OPUS 解码失败: "
                   << opus_strerror(decoded_samples);
        return {};
    }

    size_t sample_count =
        static_cast<size_t>(decoded_samples * decode_channels_);
    size_t byte_count = sample_count * sizeof(int16_t);
    std::vector<uint8_t> pcm_bytes(byte_count);
    std::memcpy(pcm_bytes.data(), pcm.data(), byte_count);
    return pcm_bytes;
}

void XiaozhiOpusCodec::configure_server_audio(int server_sample_rate,
                                              int server_channels)
{
    if (server_channels <= 0)
        server_channels = decode_channels_;
    if (server_sample_rate <= 0)
        server_sample_rate = decode_sample_rate_;

    if (server_channels != decode_channels_) {
        init_decoder(decode_sample_rate_, server_channels);
    }
    if (server_sample_rate != decode_sample_rate_) {
        LOG(WARNING) << "[小智] 服务端 TTS sample_rate="
                     << server_sample_rate
                     << "，当前播放配置 sample_rate="
                     << decode_sample_rate_
                     << "；将继续解码为播放配置的 PCM 采样率";
    }
}

void XiaozhiOpusCodec::clear_encode_buffer()
{
    encode_buffer_.clear();
}

void XiaozhiOpusCodec::init_encoder(XiaozhiProtocolConfig const &config)
{
    encode_sample_rate_ = config.audio_params.sample_rate;
    encode_channels_ = config.audio_params.channels;
    frame_duration_ms_ = config.audio_params.frame_duration_ms;
    frame_samples_ = encode_sample_rate_ * frame_duration_ms_ / 1000;

    if (encode_sample_rate_ != kPublicPcmSampleRate ||
        encode_channels_ != kPublicPcmChannels) {
        LOG(WARNING) << "[小智] 公共麦克风 PCM 固定为 16kHz mono，当前 "
                        "xiaozhi_session.audio_params 为 "
                     << encode_sample_rate_ << "Hz/" << encode_channels_
                     << "ch，请确认配置与公共音频层一致";
    }

    int error = OPUS_OK;
    encoder_ = opus_encoder_create(encode_sample_rate_, encode_channels_,
                                   OPUS_APPLICATION_VOIP, &error);
    if (error != OPUS_OK || !encoder_) {
        throw std::runtime_error(std::string("failed to create OPUS encoder: ") +
                                 opus_strerror(error));
    }

    opus_encoder_ctl(static_cast<OpusEncoder *>(encoder_),
                     OPUS_SET_SIGNAL(OPUS_SIGNAL_VOICE));
    opus_encoder_ctl(static_cast<OpusEncoder *>(encoder_),
                     OPUS_SET_BITRATE(OPUS_AUTO));
    opus_encoder_ctl(static_cast<OpusEncoder *>(encoder_),
                     OPUS_SET_COMPLEXITY(5));
}

void XiaozhiOpusCodec::init_decoder(int sample_rate, int channels)
{
    if (sample_rate <= 0)
        sample_rate = 24000;
    if (channels <= 0)
        channels = 1;

    if (decoder_) {
        opus_decoder_destroy(static_cast<OpusDecoder *>(decoder_));
        decoder_ = nullptr;
    }

    int error = OPUS_OK;
    decoder_ = opus_decoder_create(sample_rate, channels, &error);
    if (error != OPUS_OK || !decoder_) {
        throw std::runtime_error(std::string("failed to create OPUS decoder: ") +
                                 opus_strerror(error));
    }

    decode_sample_rate_ = sample_rate;
    decode_channels_ = channels;
    decode_max_frame_samples_ = sample_rate * 120 / 1000;
}

} // namespace konodoki
