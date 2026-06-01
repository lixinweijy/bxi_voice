#pragma once

#include "AudioDevice.hpp"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <functional>
#include <mutex>
#include <thread>
#include <vector>

namespace konodoki::voice_dialog
{

class AudioKeepaliveTimer {
public:
    using SendAudio =
        std::function<void(AudioDeviceFrameType *pcm, size_t sample_count)>;

    AudioKeepaliveTimer(bool enabled, int interval_ms, size_t frame_samples);
    ~AudioKeepaliveTimer();

    void start(SendAudio send_audio);
    void stop();
    void notify_audio_uploaded();

private:
    void loop();

    bool enabled_{ false };
    std::chrono::milliseconds interval_{ 0 };
    size_t frame_samples_{ 0 };
    SendAudio send_audio_;
    std::atomic_bool stop_{ false };
    std::thread thread_;
    std::mutex mutex_;
    std::condition_variable cv_;
    std::chrono::steady_clock::time_point last_audio_upload_at_{};
};

} // namespace konodoki::voice_dialog
