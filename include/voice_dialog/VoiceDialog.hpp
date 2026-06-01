#pragma once

#include "voice_dialog/IVoiceDialogSession.hpp"
#include <AudioDevice.hpp>
#include <atomic>
#include <boost/json.hpp>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <functional>
#include <memory>
#include <mutex>
#include <ng-log/logging.h>
#include <queue>
#include <sndfile.h>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace konodoki::voice_dialog
{

using VoiceDialogCustomReply =
    std::function<bool(const std::string &, std::shared_ptr<IVoiceDialogSession>)>;
using VoiceDialogResponseCallback = std::function<void(const std::string &)>;

/** 端到端语音对话编排参数；后端由配置文件 `voice_provider` 选择。 */
struct VoiceDialogOptions {
    bool save_result{ false };
    VoiceDialogCustomReply custom_reply{};
    VoiceDialogResponseCallback response_cb{};
    std::string hello{};
    std::vector<VoiceDialogMcpTool> mcp_tools{};

    VoiceDialogOptions() = default;
    VoiceDialogOptions(bool save_res, VoiceDialogCustomReply custom_rep,
                       VoiceDialogResponseCallback resp_cb,
                       std::string hello_text)
        : save_result(save_res)
        , custom_reply(std::move(custom_rep))
        , response_cb(std::move(resp_cb))
        , hello(std::move(hello_text))
    {
    }

    void add_mcp_tool(VoiceDialogMcpTool tool)
    {
        mcp_tools.push_back(std::move(tool));
    }
};

/** 端到端语音对话编排器：音频设备 + 本地音频处理 + 可插拔云端后端。 */
class VoiceDialog {
private:
    std::string config_file_path;
    std::string session_file_path;
    boost::json::value config_json;
    boost::json::value session_json;
    std::shared_ptr<AudioDeviceFrameType[]> tts_frame_buf_;
    AudioDevice audio_device_;
    int tts_audio_sample_rate_{ 16000 };
    int tts_audio_channels_{ 1 };
    std::string tts_audio_format_{ "pcm_s16le" };
    float sample_conver_rate{};
    std::queue<std::vector<AudioDeviceFrameType>> play_queue_;
    std::mutex queue_mtx_;
    std::condition_variable queue_cv_;
    bool Custom_Reply(const std::string &user_query);
    void Tts_Callback(std::vector<uint8_t> const &ttsdata);
    void ResponseCb(const std::string &modelResponse);
    void Micro_upload(bool isSpeech, AudioDeviceFrameType *micro,
                      size_t frameSize);
    void ClearSpeakerBuf();
    void StartAudioKeepalive();
    void StopAudioKeepalive();
    void NotifyAudioUploaded();
    void AudioKeepaliveLoop();
    SNDFILE *output_sndfile{};
    bool save_result{};
    bool audio_keepalive_enabled_{ false };
    int audio_keepalive_interval_ms_{ 0 };
    size_t audio_keepalive_frame_size_{ 320 };
    std::atomic_bool audio_keepalive_stop_{ false };
    std::thread audio_keepalive_thread_;
    std::mutex audio_keepalive_mtx_;
    std::condition_variable audio_keepalive_cv_;
    std::chrono::steady_clock::time_point last_audio_upload_at_{};

public:
    /** 当前语音对话后端。 */
    std::shared_ptr<IVoiceDialogSession> session;

    explicit VoiceDialog(std::string config_file, VoiceDialogOptions options);

    explicit VoiceDialog(std::string config_file, std::string session_file,
                         VoiceDialogOptions options);

    VoiceDialog(std::string config_file, bool save_result = false,
                VoiceDialogCustomReply custom_reply = nullptr,
                VoiceDialogResponseCallback response_cb = nullptr,
                std::string hello = "");

    VoiceDialog(std::string config_file, std::string session_file,
                bool save_result = false,
                VoiceDialogCustomReply custom_reply = nullptr,
                VoiceDialogResponseCallback response_cb = nullptr,
                std::string hello = "");

    void Run();
    void Stop();
    ~VoiceDialog();
};

} // namespace konodoki::voice_dialog

namespace konodoki
{
using VoiceDialog = voice_dialog::VoiceDialog;
using VoiceDialogOptions = voice_dialog::VoiceDialogOptions;
using VoiceDialogCustomReply = voice_dialog::VoiceDialogCustomReply;
using VoiceDialogResponseCallback = voice_dialog::VoiceDialogResponseCallback;
using VoiceDialogMcpTool = voice_dialog::VoiceDialogMcpTool;
} // namespace konodoki
