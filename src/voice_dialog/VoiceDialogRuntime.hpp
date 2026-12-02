#pragma once

#include "AudioKeepaliveTimer.hpp"
#include "AudioPlaybackQueue.hpp"
#include "AudioDevice.hpp"
#include "SpeechUploadGate.hpp"
#include "TtsAudioPipeline.hpp"
#include "VoiceDialogConfig.hpp"
#include "VoiceBackend.hpp"
#include "WavRecordingSink.hpp"
#include "voice_dialog/VoiceDialogOptions.hpp"

#include <atomic>
#include <cstddef>
#include <memory>
#include <string>
#include <vector>

namespace konodoki::voice_dialog
{

class VoiceDialogRuntime : public VoiceDialogCommandSink {
public:
    explicit VoiceDialogRuntime(std::string config_file,
                                VoiceDialogOptions options);
    VoiceDialogRuntime(std::string config_file, std::string session_file,
                       VoiceDialogOptions options);
    ~VoiceDialogRuntime();

    void Run();
    void Stop();
    void BeepAlarm();

private:
    void send_tts_text(bool first_chunk, bool last_chunk,
                       std::string text) override;
    void send_text(std::string text) override;
    void send_external_context(std::string text) override;

    VoiceDialogRuntime(VoiceDialogLoadedConfig config,
                       VoiceDialogOptions options);

    void Initialize(VoiceDialogOptions options);
    void handle_backend_event(BackendEvent event);
    bool has_builtin_custom_reply(std::string const &user_query);
    void emit_model_response(std::string const &model_response);
    void emit_status(std::string const &status);
    void handle_microphone_frame(bool is_speech, AudioDeviceFrameType *micro,
                                 size_t frame_size);
    bool backend_supports(BackendCapability capability) const;

    VoiceDialogLoadedConfig config_;
    VoiceDialogStatusCallback status_cb_;
    AudioDevice audio_device_;
    AudioPlaybackQueue playback_;
    TtsAudioPipeline tts_audio_;
    AudioKeepaliveTimer audio_keepalive_;
    WavRecordingSink recording_;
    SpeechUploadGate speech_upload_gate_;
    std::atomic_bool stopped_{ false };
    std::shared_ptr<VoiceBackend> backend_;
};

} // namespace konodoki::voice_dialog
