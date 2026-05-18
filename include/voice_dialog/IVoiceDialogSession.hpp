#pragma once

#include <boost/json.hpp>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace konodoki::voice_dialog
{

/** 服务端下发的 TTS PCM（格式由具体后端约定，当前为 int16 小端字节流）。 */
using TtsAudioHandler = std::function<void(std::vector<uint8_t>)>;

/** 用户一句说完（例如 ASR 结束）时的文本。 */
using UserSpeechHandler = std::function<void(std::string const &)>;

/** 模型本轮文本回复结束。 */
using ModelResponseHandler = std::function<void(std::string const &)>;

/** MCP 工具调用处理函数。参数是 MCP tools/call 的 arguments 对象。 */
using McpToolHandler =
    std::function<boost::json::value(boost::json::object const &)>;

/** 一个可暴露给支持 MCP 的后端的本地工具。 */
struct VoiceDialogMcpTool {
    std::string name;
    std::string description;
    boost::json::value input_schema;
    McpToolHandler handler{};
};

/**
 * 与 IVoiceDialogSession 配套的回调；不同后端可忽略部分回调是否触发。
 */
struct VoiceDialogSessionOptions {
    TtsAudioHandler on_tts_audio{};
    UserSpeechHandler on_user_speech_end{};
    ModelResponseHandler on_model_response{};
    /** 会话就绪后自动发送的问候（空则不发送）。 */
    std::string hello_text{};
    /** 支持 MCP 的后端会向服务端暴露这些本地工具。 */
    std::vector<VoiceDialogMcpTool> mcp_tools{};
};

/**
 * 语音实时对话会话抽象：与厂商无关。具体协议由后端实现。
 *
 * 应用层（编排音频设备、本地 VAD 等）只应依赖此接口。
 */
class IVoiceDialogSession {
public:
    virtual ~IVoiceDialogSession() = default;

    virtual void run() = 0;
    virtual void stop() = 0;

    /** 用量/计费摘要；不支持的后端可返回空字符串。 */
    virtual std::string usage_report() const = 0;

    /** 建立传输后的首包业务握手（如豆包 StartConnection）。 */
    virtual void begin_backend_connection() = 0;
    virtual void end_backend_connection() = 0;

    /** 开始/结束一轮对话会话（配置格式由后端解释）。 */
    virtual void begin_conversation(
        boost::json::value &session_config,
        std::function<void()> on_user_barge_in) = 0;
    virtual void end_conversation() = 0;

    virtual void send_greeting(std::string text) = 0;

    /** 上行麦克风 PCM，int16 单声道，sample_count 为采样点数。 */
    virtual void send_microphone_frame(int16_t *pcm, size_t sample_count) = 0;

    virtual void push_tts_text(bool first_chunk, bool last_chunk,
                               std::string text) = 0;
    virtual void push_text_query(std::string text) = 0;
    virtual void push_external_context(std::string context_text) = 0;

    /** 丢弃当前 TTS 句子（后端特有语义，其它实现可为空操作）。 */
    virtual void notify_drop_current_tts_sentence() = 0;

    /** 本地唤醒词被检测到；支持唤醒打断的后端可发送自己的私有事件。 */
    virtual void notify_wake_word_detected(std::string keyword) = 0;
};

} // namespace konodoki::voice_dialog

namespace konodoki
{
using IVoiceDialogSession = voice_dialog::IVoiceDialogSession;
using VoiceDialogSessionOptions = voice_dialog::VoiceDialogSessionOptions;
using VoiceDialogMcpTool = voice_dialog::VoiceDialogMcpTool;
using McpToolHandler = voice_dialog::McpToolHandler;
} // namespace konodoki
