#pragma once

namespace konodoki::voice_dialog
{

class SpeechUploadGate {
public:
    explicit SpeechUploadGate(int delay_frames = 50);

    bool should_upload(bool is_speech);
    void reset();

private:
    int delay_frames_{ 50 };
    int silence_count_{ 0 };
};

} // namespace konodoki::voice_dialog
