#pragma once

#include "AudioDevice.hpp"

#include <atomic>
#include <condition_variable>
#include <mutex>
#include <queue>
#include <thread>
#include <vector>

namespace konodoki::voice_dialog
{

class AudioPlaybackQueue {
public:
    explicit AudioPlaybackQueue(AudioDevice &audio_device);
    ~AudioPlaybackQueue();

    void start();
    void stop();
    void clear();
    void enqueue(std::vector<AudioDeviceFrameType> samples);

private:
    void loop();

    AudioDevice &audio_device_;
    std::queue<std::vector<AudioDeviceFrameType>> queue_;
    std::mutex mutex_;
    std::condition_variable cv_;
    std::atomic_bool stop_{ false };
    std::thread thread_;
};

} // namespace konodoki::voice_dialog
