#include "AudioPlaybackQueue.hpp"

#include <utility>

namespace konodoki::voice_dialog
{

AudioPlaybackQueue::AudioPlaybackQueue(AudioDevice &audio_device)
    : audio_device_(audio_device)
{
}

AudioPlaybackQueue::~AudioPlaybackQueue()
{
    stop();
}

void AudioPlaybackQueue::start()
{
    if (thread_.joinable()) {
        return;
    }
    stop_.store(false);
    thread_ = std::thread([this]() { loop(); });
}

void AudioPlaybackQueue::stop()
{
    stop_.store(true);
    cv_.notify_all();
    if (thread_.joinable()) {
        thread_.join();
    }
}

void AudioPlaybackQueue::clear()
{
    std::lock_guard<std::mutex> lock(mutex_);
    std::queue<std::vector<AudioDeviceFrameType>> empty;
    std::swap(queue_, empty);
}

void AudioPlaybackQueue::enqueue(std::vector<AudioDeviceFrameType> samples)
{
    if (samples.empty()) {
        return;
    }
    {
        std::lock_guard<std::mutex> lock(mutex_);
        queue_.push(std::move(samples));
    }
    cv_.notify_one();
}

void AudioPlaybackQueue::loop()
{
    while (true) {
        std::vector<AudioDeviceFrameType> buffer;
        {
            std::unique_lock<std::mutex> lock(mutex_);
            cv_.wait(lock, [this] {
                return stop_.load() || !queue_.empty();
            });
            if (stop_.load() && queue_.empty()) {
                break;
            }
            buffer = std::move(queue_.front());
            queue_.pop();
        }
        audio_device_.waitPlayingConsumption();
        audio_device_.write(buffer.data(), buffer.size());
    }
}

} // namespace konodoki::voice_dialog
