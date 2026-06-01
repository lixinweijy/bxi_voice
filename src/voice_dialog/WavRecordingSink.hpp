#pragma once

#include "AudioDevice.hpp"

#include <cstddef>
#include <sndfile.h>
#include <string>

namespace konodoki::voice_dialog
{

class WavRecordingSink {
public:
    WavRecordingSink(bool enabled, std::string path);
    ~WavRecordingSink();

    WavRecordingSink(WavRecordingSink const &) = delete;
    WavRecordingSink &operator=(WavRecordingSink const &) = delete;

    void write(AudioDeviceFrameType const *pcm, size_t sample_count);

private:
    SNDFILE *file_{};
};

} // namespace konodoki::voice_dialog
