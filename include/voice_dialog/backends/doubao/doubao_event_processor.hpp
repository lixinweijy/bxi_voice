#pragma once

#include "voice_dialog/backends/doubao/doubao_protocol.hpp"
#include <boost/json.hpp>
#include <functional>
#include <mutex>
#include <sstream>
#include <string>
#include <unordered_map>
#include <vector>

namespace konodoki
{

using DoubaoSessionTTSCb = std::function<void(const std::vector<uint8_t> &)>;
using DoubaoSessionCustomReply = std::function<void(const std::string &)>;
using DoubaoSessionResponseCb = std::function<void(const std::string &)>;

/** 传入 DoubaoSession 的会话侧回调与问候语（由后端工厂组装）。 */
struct DoubaoSessionOptions {
    DoubaoSessionTTSCb on_tts{};
    DoubaoSessionCustomReply on_custom_reply{};
    DoubaoSessionResponseCb on_response{};
    std::string hello_text;
};

/**
 * 对话事件处理：解析服务端事件、维护会话状态、组包发送。
 * 默认事件表为静态成员函数指针；可通过 register_event_plugin 覆盖或扩展。
 */
class DoubaoEventProcessor {
public:
    using EventHandlerMemFn =
        void (DoubaoEventProcessor::*)(const DoubaoBinaryPacket &);

    explicit DoubaoEventProcessor(DoubaoSessionOptions opts);

    /** 运行时注册/覆盖某事件的处理函数（需在首包到达前注册）。线程安全。 */
    static void register_event_plugin(int event_id, EventHandlerMemFn handler);

    void bind_send(std::function<void(const std::vector<uint8_t> &)> sync_send,
                   std::function<void(std::vector<uint8_t>)> async_send);

    void handle_incoming_packet(DoubaoBinaryPacket p);

    std::string getUsage() const;
    void LostOneSentence();

    void handle_error(const DoubaoBinaryPacket &p);
    void StartConnection();
    void RestartConnectionAndSession();
    void FinishConnection();
    void StartSession(boost::json::value &session_jv,
                      std::function<void(void)> interrup_speaker_fuc);
    void FinishSession();
    void SayHello(std::string hello);
    void TaskRequest(int16_t *data, size_t size);
    void ChatTTSText(bool start, bool end, std::string str);
    void ChatTextQuery(std::string str);
    void ChatRAGText(std::string str);

private:
    static const std::unordered_map<int, EventHandlerMemFn> &default_handlers();
    static EventHandlerMemFn resolve_handler(int event_id);

    void dispatch_event(int event_id, const DoubaoBinaryPacket &p);

    void handle_session_started(const DoubaoBinaryPacket &p);
    void handle_session_finished(const DoubaoBinaryPacket &p);
    void handle_usage_response(const DoubaoBinaryPacket &p);
    void handle_tts_sentence_start(const DoubaoBinaryPacket &p);
    void handle_tts_sentence_end(const DoubaoBinaryPacket &p);
    void handle_tts_audio(const DoubaoBinaryPacket &p);
    void handle_asr_info(const DoubaoBinaryPacket &p);
    void handle_asr_response(const DoubaoBinaryPacket &p);
    void handle_asr_ended(const DoubaoBinaryPacket &p);
    void handle_chat_response(const DoubaoBinaryPacket &p);
    void handle_chat_ended(const DoubaoBinaryPacket &p);

    std::function<void(const std::vector<uint8_t> &)> send_sync_;
    std::function<void(std::vector<uint8_t>)> send_async_;

    DoubaoSessionTTSCb tts_cb_;
    DoubaoSessionCustomReply custom_reply_;
    DoubaoSessionResponseCb response_cb_;
    std::string hello_text_;

    std::string session_id;
    bool session_started_{};
    std::string dialog_id;
    boost::json::value session_config_snapshot_;
    bool has_session_config_snapshot_{ false };
    std::stringstream ASR_stream_;
    std::stringstream ChatResponse_stream_;
    int64_t in_text_token_sum{};
    int64_t in_audio_token_sum{};
    int64_t out_text_token_sum{};
    int64_t out_audio_token_sum{};
    int64_t cached_text_token_sum{};
    std::function<void(void)> interrup_speaker_fuc_;
    std::function<void(void)> restart_interrup_speaker_fuc_;
    int sentence_wait_ = 0;
    bool restarting_session_{ false };
};

} // namespace konodoki
