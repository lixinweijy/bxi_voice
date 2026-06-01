#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#include "backends/doubao/doubao_config.hpp"

namespace konodoki
{

class DoubaoAudioFrameCache {
public:
    explicit DoubaoAudioFrameCache(size_t max_samples);

    void push(int16_t const *pcm, size_t sample_count);
    std::deque<std::vector<int16_t>> drain();

private:
    size_t max_samples_{};
    std::mutex mtx_;
    std::deque<std::vector<int16_t>> frames_;
    size_t samples_{};
};

struct DoubaoUsageStats {
    int64_t input_text_tokens{};
    int64_t input_audio_tokens{};
    int64_t output_text_tokens{};
    int64_t output_audio_tokens{};
    int64_t cached_text_tokens{};

    void add(int64_t input_text, int64_t input_audio,
             int64_t output_text, int64_t output_audio);
    void add_cached_text(int64_t value);
    std::string report() const;
};

struct DoubaoSessionState {
    explicit DoubaoSessionState(size_t max_cached_audio_samples);

    void reset_response_streams();

    std::string session_id;
    bool session_started{};
    std::string dialog_id;
    DoubaoTurnConfig turn_config_snapshot;
    bool has_turn_config_snapshot{ false };

    std::stringstream asr_stream;
    std::stringstream chat_response_stream;
    int sentence_wait{};
    bool restarting_session{ false };
    DoubaoUsageStats usage;

    std::atomic_bool reconnecting_after_wake{ false };
    std::mutex reconnect_thread_mtx;
    std::thread reconnect_thread;
    DoubaoAudioFrameCache cached_audio;
};

} // namespace konodoki
