#pragma once

#include "voice_dialog/VoiceDialogMcp.hpp"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace konodoki::voice_dialog
{

enum class BackendEventType {
    TtsAudio,
    UserSpeechEnd,
    ModelResponse,
    UserBargeIn,
    Status,
    Error
};

struct BackendEvent {
    BackendEventType type{};
    std::string text;
    std::vector<uint8_t> audio;

    static BackendEvent tts_audio(std::vector<uint8_t> value)
    {
        BackendEvent event;
        event.type = BackendEventType::TtsAudio;
        event.audio = std::move(value);
        return event;
    }

    static BackendEvent user_speech_end(std::string value)
    {
        BackendEvent event;
        event.type = BackendEventType::UserSpeechEnd;
        event.text = std::move(value);
        return event;
    }

    static BackendEvent model_response(std::string value)
    {
        BackendEvent event;
        event.type = BackendEventType::ModelResponse;
        event.text = std::move(value);
        return event;
    }

    static BackendEvent user_barge_in()
    {
        BackendEvent event;
        event.type = BackendEventType::UserBargeIn;
        return event;
    }

    static BackendEvent status(std::string value)
    {
        BackendEvent event;
        event.type = BackendEventType::Status;
        event.text = std::move(value);
        return event;
    }

    static BackendEvent error(std::string value)
    {
        BackendEvent event;
        event.type = BackendEventType::Error;
        event.text = std::move(value);
        return event;
    }
};

using BackendEventHandler = std::function<void(BackendEvent)>;
using BackendWaitForUserHandler = std::function<void()>;

enum class BackendCapability : uint32_t {
    AudioInput = 1u << 0,
    Greeting = 1u << 1,
    TtsTextInput = 1u << 2,
    TextInput = 1u << 3,
    ExternalContext = 1u << 4,
    CancelResponse = 1u << 5,
    WakeWord = 1u << 6
};

using BackendCapabilities = uint32_t;

constexpr BackendCapabilities backend_capability(BackendCapability capability)
{
    return static_cast<BackendCapabilities>(capability);
}

constexpr BackendCapabilities operator|(BackendCapability lhs,
                                       BackendCapability rhs)
{
    return backend_capability(lhs) | backend_capability(rhs);
}

constexpr BackendCapabilities operator|(BackendCapabilities lhs,
                                       BackendCapability rhs)
{
    return lhs | backend_capability(rhs);
}

constexpr bool backend_has_capability(BackendCapabilities capabilities,
                                      BackendCapability capability)
{
    return (capabilities & backend_capability(capability)) != 0;
}

/**
 * 与 VoiceBackend 配套的回调；不同后端可忽略部分回调是否触发。
 */
struct VoiceBackendOptions {
    BackendEventHandler on_event{};
    /** 后端需要外部用户确认时调用；CLI 可在这里等待回车，库层不直接读 stdin。 */
    BackendWaitForUserHandler wait_for_user{};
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
class VoiceBackend {
public:
    virtual ~VoiceBackend() = default;

    virtual void run() = 0;
    virtual void stop() = 0;

    virtual BackendCapabilities capabilities() const = 0;
    virtual void connect() = 0;
    virtual void disconnect() = 0;
    virtual void start_turn() = 0;
    virtual void stop_turn() = 0;
    virtual void send_greeting(std::string text) = 0;
    virtual void send_audio(int16_t *pcm, size_t sample_count) = 0;
    virtual void send_tts_text(bool first_chunk, bool last_chunk,
                               std::string text) = 0;
    virtual void send_text(std::string text) = 0;
    virtual void send_external_context(std::string context_text) = 0;
    virtual void cancel_response() = 0;
    virtual void wake_word(std::string keyword) = 0;
};

} // namespace konodoki::voice_dialog

namespace konodoki
{
using VoiceBackend = voice_dialog::VoiceBackend;
using VoiceBackendOptions = voice_dialog::VoiceBackendOptions;
using BackendCapability = voice_dialog::BackendCapability;
using BackendCapabilities = voice_dialog::BackendCapabilities;
} // namespace konodoki
