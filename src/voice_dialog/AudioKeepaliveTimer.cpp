#include "AudioKeepaliveTimer.hpp"

#include <utility>

namespace konodoki::voice_dialog
{

AudioKeepaliveTimer::AudioKeepaliveTimer(bool enabled, int interval_ms,
                                         size_t frame_samples)
    : enabled_(enabled && interval_ms > 0 && frame_samples > 0)
    , interval_(std::chrono::milliseconds(interval_ms))
    , frame_samples_(frame_samples)
{
}

AudioKeepaliveTimer::~AudioKeepaliveTimer()
{
    stop();
}

void AudioKeepaliveTimer::start(SendAudio send_audio)
{
    if (!enabled_ || thread_.joinable()) {
        return;
    }
    send_audio_ = std::move(send_audio);
    if (!send_audio_) {
        return;
    }
    {
        std::lock_guard<std::mutex> lock(mutex_);
        last_audio_upload_at_ = std::chrono::steady_clock::now();
    }
    stop_.store(false);
    thread_ = std::thread([this]() { loop(); });
}

void AudioKeepaliveTimer::stop()
{
    stop_.store(true);
    cv_.notify_all();
    if (thread_.joinable()) {
        thread_.join();
    }
}

void AudioKeepaliveTimer::notify_audio_uploaded()
{
    if (!enabled_) {
        return;
    }
    {
        std::lock_guard<std::mutex> lock(mutex_);
        last_audio_upload_at_ = std::chrono::steady_clock::now();
    }
    cv_.notify_all();
}

void AudioKeepaliveTimer::loop()
{
    using Clock = std::chrono::steady_clock;
    std::vector<AudioDeviceFrameType> silence(frame_samples_, 0);

    std::unique_lock<std::mutex> lock(mutex_);
    while (!stop_.load()) {
        auto const observed_last_upload = last_audio_upload_at_;
        auto const due = observed_last_upload + interval_;
        bool woke_for_state_change = cv_.wait_until(
            lock, due, [this, observed_last_upload]() {
                return stop_.load() ||
                       last_audio_upload_at_ != observed_last_upload;
            });
        if (stop_.load()) {
            break;
        }
        if (woke_for_state_change) {
            continue;
        }

        lock.unlock();
        send_audio_(silence.data(), silence.size());
        lock.lock();
        last_audio_upload_at_ = Clock::now();
    }
}

} // namespace konodoki::voice_dialog
