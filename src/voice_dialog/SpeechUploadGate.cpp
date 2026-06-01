#include "SpeechUploadGate.hpp"

namespace konodoki::voice_dialog
{

SpeechUploadGate::SpeechUploadGate(int delay_frames)
    : delay_frames_(delay_frames)
{
}

bool SpeechUploadGate::should_upload(bool is_speech)
{
    if (is_speech) {
        if (silence_count_ > 0)
            silence_count_ -= 2;
    } else {
        if (silence_count_ < delay_frames_)
            silence_count_++;
    }
    return silence_count_ < delay_frames_;
}

void SpeechUploadGate::reset()
{
    silence_count_ = 0;
}

} // namespace konodoki::voice_dialog
