#include "DoubaoSessionState.hpp"

#include <utility>

namespace konodoki
{

DoubaoAudioFrameCache::DoubaoAudioFrameCache(size_t max_samples)
    : max_samples_(max_samples)
{
}

void DoubaoAudioFrameCache::push(int16_t const *pcm, size_t sample_count)
{
    if (!pcm || sample_count == 0) {
        return;
    }

    std::vector<int16_t> frame(pcm, pcm + sample_count);
    std::lock_guard<std::mutex> lock(mtx_);
    samples_ += frame.size();
    frames_.push_back(std::move(frame));

    while (samples_ > max_samples_ && !frames_.empty()) {
        samples_ -= frames_.front().size();
        frames_.pop_front();
    }
}

std::deque<std::vector<int16_t>> DoubaoAudioFrameCache::drain()
{
    std::lock_guard<std::mutex> lock(mtx_);
    std::deque<std::vector<int16_t>> frames;
    frames.swap(frames_);
    samples_ = 0;
    return frames;
}

void DoubaoUsageStats::add(int64_t input_text, int64_t input_audio,
                           int64_t output_text, int64_t output_audio)
{
    input_text_tokens += input_text;
    input_audio_tokens += input_audio;
    output_text_tokens += output_text;
    output_audio_tokens += output_audio;
}

void DoubaoUsageStats::add_cached_text(int64_t value)
{
    cached_text_tokens += value;
}

std::string DoubaoUsageStats::report() const
{
    std::stringstream ss;
    ss << '\n'
       << "[消耗统计]\n"
       << "输入: 文本(" << input_text_tokens << ") 音频("
       << input_audio_tokens << ")\n"
       << "输出: 文本(" << output_text_tokens << ") 音频("
       << output_audio_tokens << ")\n"
       << "总共消耗Tokens:"
       << input_text_tokens + input_audio_tokens + output_text_tokens +
              output_audio_tokens
       << '\n'
       << "缓存命中: " << cached_text_tokens;
    return ss.str();
}

DoubaoSessionState::DoubaoSessionState(size_t max_cached_audio_samples)
    : cached_audio(max_cached_audio_samples)
{
}

void DoubaoSessionState::reset_response_streams()
{
    std::stringstream().swap(asr_stream);
    std::stringstream().swap(chat_response_stream);
    sentence_wait = 0;
}

} // namespace konodoki
