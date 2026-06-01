#pragma once

#include "AudioDevice.hpp"
#include "VoiceBackendConfig.hpp"
#include "mcp/McpPluginLoader.hpp"

#include <string>

namespace konodoki::voice_dialog
{

constexpr int kVoiceDialogPcmSampleRate = 16000;
constexpr int kVoiceDialogPcmChannels = 1;
constexpr int kVoiceDialogFrameSize = 320;
constexpr char kVoiceDialogPcmFormat[] = "pcm_s16le";

struct VoiceDialogTtsAudioConfig {
    int sample_rate{ kVoiceDialogPcmSampleRate };
    int channels{ kVoiceDialogPcmChannels };
    std::string format{ kVoiceDialogPcmFormat };
};

struct VoiceDialogAudioKeepaliveConfig {
    bool enabled{ false };
    int interval_ms{ 0 };
    int frame_samples{ kVoiceDialogFrameSize };
};

struct VoiceDialogLoadedConfig {
    std::string config_file_path;
    std::string session_file_path;
    std::string backend_id{ "doubao" };
    VoiceBackendConnectionConfig backend_connection;
    VoiceBackendTurnConfig backend_turn;
    McpLoaderConfig mcp;
    WakeWordConfig wake_word;
    AudioDeviceConfig audio_device;
    VoiceDialogTtsAudioConfig tts_audio;
    VoiceDialogAudioKeepaliveConfig audio_keepalive;
};

class VoiceDialogConfigLoader {
public:
    VoiceDialogLoadedConfig load(std::string config_file_path) const;
    VoiceDialogLoadedConfig load(std::string config_file_path,
                                 std::string session_file_path) const;
};

} // namespace konodoki::voice_dialog
