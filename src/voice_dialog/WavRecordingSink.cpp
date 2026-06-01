#include "WavRecordingSink.hpp"

#include "VoiceDialogConfig.hpp"

#include <ng-log/logging.h>
#include <utility>

namespace konodoki::voice_dialog
{

WavRecordingSink::WavRecordingSink(bool enabled, std::string path)
{
    if (!enabled) {
        return;
    }

    SF_INFO sfinfo;
    sfinfo.samplerate = kVoiceDialogPcmSampleRate;
    sfinfo.channels = kVoiceDialogPcmChannels;
    sfinfo.format = SF_FORMAT_WAV | SF_FORMAT_PCM_16;
    sfinfo.frames = 0;
    file_ = sf_open(path.c_str(), SFM_WRITE, &sfinfo);
    if (!file_) {
        LOG(ERROR) << "无法创建wav文件: " << path;
    }
}

WavRecordingSink::~WavRecordingSink()
{
    if (file_) {
        sf_close(file_);
    }
}

void WavRecordingSink::write(AudioDeviceFrameType const *pcm,
                             size_t sample_count)
{
    if (!file_ || !pcm || sample_count == 0) {
        return;
    }
    sf_write_short(file_, pcm, sample_count);
}

} // namespace konodoki::voice_dialog
