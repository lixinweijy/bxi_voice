/***
 * @Author: konodoki 1326898804@qq.com
 * @Description: 应用编排：音频设备 + IVoiceDialogSession（可插拔后端）。
 */
#ifndef DOUBAO_HEADER
#define DOUBAO_HEADER

#include "doubao_event_processor.hpp"
#include "voice_dialog/IVoiceDialogSession.hpp"
#include <AudioDevice.hpp>
#include <boost/json.hpp>
#include <condition_variable>
#include <cstddef>
#include <cstring>
#include <functional>
#include <memory>
#include <mutex>
#include <ng-log/logging.h>
#include <queue>
#include <sndfile.h>
#include <string>
#include <utility>
#include <vector>

namespace konodoki
{

using DoubaoCustomReply =
    std::function<bool(const std::string &, std::shared_ptr<IVoiceDialogSession>)>;

/** 收敛可选参数；后端由配置文件 `voice_provider` 选择（默认 doubao）。 */
struct DoubaoOptions {
    bool save_result{ false };
    DoubaoCustomReply custom_reply{};
    DoubaoSessionResponseCb response_cb{};
    std::string hello{};

    DoubaoOptions() = default;
    DoubaoOptions(bool save_res, DoubaoCustomReply custom_rep,
                  DoubaoSessionResponseCb resp_cb, std::string hello_text)
        : save_result(save_res)
        , custom_reply(std::move(custom_rep))
        , response_cb(std::move(resp_cb))
        , hello(std::move(hello_text))
    {
    }
};

class Doubao {
private:
    std::string config_file_path;
    std::string session_file_path;
    boost::json::value config_json;
    boost::json::value session_json;
    std::shared_ptr<AudioDeviceFrameType[]> tts_frame_buf_;
    AudioDevice audio_device_;
    float sample_conver_rate{};
    std::queue<std::vector<AudioDeviceFrameType>> play_queue_;
    std::mutex queue_mtx_;
    std::condition_variable queue_cv_;
    bool Custom_Reply(const std::string &user_query);
    void Tts_Callback(std::vector<uint8_t> &ttsdata);
    void ResponseCb(const std::string &modelResponse);
    void Micro_upload(bool isSpeech, AudioDeviceFrameType *micro,
                      size_t frameSize);
    void ClearSpeakerBuf();
    SNDFILE *output_sndfile{};
    bool save_result{};

public:
    /** 当前语音对话后端（豆包或其它已注册实现）。 */
    std::shared_ptr<IVoiceDialogSession> sesson;

    explicit Doubao(std::string config_file, std::string session_file,
                      DoubaoOptions options);

    Doubao(std::string config_file, std::string session_file,
           bool save_result = false,
           DoubaoCustomReply custom_reply = nullptr,
           DoubaoSessionResponseCb response_cb = nullptr,
           std::string hello = "");

    void Run();
    void Stop();
    ~Doubao();
};

} // namespace konodoki

#endif
