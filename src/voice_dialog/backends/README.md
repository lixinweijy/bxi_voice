# 语音对话后端实现指南

这个目录用于放置具体厂商/API 的语音对话后端实现。公共应用层应该只依赖：

```cpp
#include "voice_dialog/VoiceDialog.hpp"
#include "voice_dialog/IVoiceDialogSession.hpp"
```

厂商协议、WebSocket/HTTP 传输、事件解析、鉴权字段等，都应该收敛到对应后端目录里，例如：

```text
src/voice_dialog/backends/doubao/
include/voice_dialog/backends/doubao/
```

新增一个后端时，目标是：只新增一个 backend adapter，不修改 `VoiceDialog`、`AudioDevice`、主程序和本地音频编排逻辑。

## 后端职责

一个后端需要负责：

- 读取自己的连接配置，例如 API key、endpoint、model 等。
- 建立并维护和服务商的连接。
- 把服务商事件转换为统一的 `VoiceDialogSessionOptions` 回调。
- 把 `IVoiceDialogSession` 的统一方法转换成服务商请求。
- 在支持时返回用量统计。

公共层 `VoiceDialog` 负责：

- 本地麦克风采集。
- 本地 VAD 判断。
- 音频上传节流。
- TTS 音频重采样和播放。
- 自定义回复逻辑。
- 根据 `voice_provider` 选择后端。

后端不应该反过来控制这些公共编排逻辑。

## 推荐目录结构

以一个叫 `myapi` 的新后端为例：

```text
include/voice_dialog/backends/myapi/
  MyApiSession.hpp
  myapi_voice_backend.hpp
  myapi_protocol.hpp        # 可选：协议组包/解包
  MyApiTransport.hpp        # 可选：WebSocket/HTTP 传输

src/voice_dialog/backends/myapi/
  MyApiSession.cpp
  myapi_voice_backend.cpp
  myapi_protocol.cpp        # 可选
  MyApiTransport.cpp        # 可选
```

命名原则：

- `VoiceDialog`、`IVoiceDialogSession` 是公共抽象。
- `DoubaoSession`、`MyApiSession` 是具体厂商实现。
- 厂商名只应该出现在后端目录内部。
- 主程序和公共编排层不应该 include `myapi_protocol.hpp` 这类厂商协议头。

## 必须实现的接口

每个后端都必须实现 `IVoiceDialogSession`：

```cpp
#include "voice_dialog/IVoiceDialogSession.hpp"

namespace konodoki
{

class MyApiSession : public voice_dialog::IVoiceDialogSession {
public:
    MyApiSession(boost::json::value &connection_config,
                 voice_dialog::VoiceDialogSessionOptions options);

    void run() override;
    void stop() override;
    std::string usage_report() const override;

    void begin_backend_connection() override;
    void end_backend_connection() override;

    void begin_conversation(
        boost::json::value &session_config,
        std::function<void()> on_user_barge_in) override;
    void end_conversation() override;

    void send_greeting(std::string text) override;
    void send_microphone_frame(int16_t *pcm, size_t sample_count) override;

    void push_tts_text(bool first_chunk, bool last_chunk,
                       std::string text) override;
    void push_text_query(std::string text) override;
    void push_external_context(std::string context_text) override;

    void notify_drop_current_tts_sentence() override;
    void notify_wake_word_detected(std::string keyword) override;
};

} // namespace konodoki
```

## 接口语义

`run()`

启动后端事件循环。WebSocket 后端通常在这里运行 `io_context.run()` 或类似逻辑。

`stop()`

停止事件循环，释放网络连接和后台任务。

`usage_report()`

返回人类可读的用量统计。服务商不支持时可以返回空字符串。

`begin_backend_connection()`

发送服务商级别的连接初始化请求。例如豆包的 StartConnection。

`end_backend_connection()`

发送服务商级别的连接结束请求。

`begin_conversation(session_config, on_user_barge_in)`

开始一轮语音会话。`session_config` 的 JSON 格式由后端自己解释。

`on_user_barge_in` 是公共层提供的“用户打断”回调。后端检测到用户打断时调用它，公共层会清理本地播放队列。

`end_conversation()`

结束当前语音会话。

`send_greeting(text)`

发送开场白或问候语。空字符串可以忽略。

`send_microphone_frame(pcm, sample_count)`

上传麦克风 PCM。当前公共层传入的是：

```text
int16_t
16 kHz
mono
sample_count 表示采样点数量，不是字节数
```

如果服务商要求别的格式，应在后端内部转换，或者明确扩展公共接口。

`push_tts_text(first_chunk, last_chunk, text)`

让服务商合成应用层主动推送的文本。这个接口主要用于自定义回复。

`push_text_query(text)`

发送纯文本用户 query。

`push_external_context(context_text)`

发送 RAG、外部知识库或其它上下文文本。

`notify_drop_current_tts_sentence()`

通知后端丢弃或忽略当前 TTS 句子。服务商不支持时可以空实现。

`notify_wake_word_detected(keyword)`

通知后端本地唤醒词已触发。支持“唤醒打断”的服务商应在这里发送自己的私有事件；
例如小智后端会发送 `abort`，并带上 `wake_word_detected` 原因。服务商没有对应
客户端事件时可以空实现或只打印日志。

## 必须处理的回调

`MyApiSession` 构造函数会收到：

```cpp
voice_dialog::VoiceDialogSessionOptions options;
```

后端需要保存这些回调，并在服务商事件到来时调用：

```cpp
options_.on_tts_audio(std::move(pcm_bytes));
options_.on_user_speech_end(user_text);
options_.on_model_response(model_text);
```

三个回调含义：

`on_tts_audio`

服务商返回 TTS 音频时调用。当前公共层期望 TTS 数据是 little-endian int16 PCM 字节流。如果服务商返回 mp3、opus、float pcm 或其它格式，后端需要先转成公共层能播放的格式。

`on_user_speech_end`

服务商 ASR 结束并得到用户文本时调用。公共层会基于这个文本执行自定义回复逻辑。

`on_model_response`

模型产生回复文本时调用。通常在一轮回复完成或得到有意义片段时触发。

## Factory 实现

每个后端需要一个 factory，把 `voice_provider` 字符串映射到具体 session。

头文件示例：

```cpp
#pragma once

#include "voice_dialog/IVoiceDialogSessionFactory.hpp"

namespace konodoki::voice_dialog
{

class MyApiVoiceDialogFactory final : public IVoiceDialogSessionFactory {
public:
    std::string backend_id() const override;

    std::shared_ptr<IVoiceDialogSession>
    create(boost::json::value &connection_config,
           VoiceDialogSessionOptions options) override;
};

void register_myapi_voice_backend();

} // namespace konodoki::voice_dialog
```

实现文件示例：

```cpp
#include "voice_dialog/backends/myapi/myapi_voice_backend.hpp"

#include "voice_dialog/backends/myapi/MyApiSession.hpp"

namespace konodoki::voice_dialog
{

std::string MyApiVoiceDialogFactory::backend_id() const
{
    return "myapi";
}

std::shared_ptr<IVoiceDialogSession>
MyApiVoiceDialogFactory::create(boost::json::value &connection_config,
                                VoiceDialogSessionOptions options)
{
    return std::make_shared<MyApiSession>(connection_config,
                                          std::move(options));
}

void register_myapi_voice_backend()
{
    VoiceDialogBackendRegistry::instance().register_backend(
        std::make_unique<MyApiVoiceDialogFactory>());
}

} // namespace konodoki::voice_dialog
```

`backend_id()` 返回值就是配置里的 `voice_provider`。

## 注册后端

修改：

```text
src/voice_dialog/voice_dialog_registry.cpp
```

加入头文件：

```cpp
#include "voice_dialog/backends/myapi/myapi_voice_backend.hpp"
```

然后在 `register_builtin_voice_backends()` 里注册：

```cpp
void register_builtin_voice_backends()
{
    register_doubao_voice_backend();
    register_myapi_voice_backend();
}
```

不要依赖全局变量构造函数做注册。项目当前使用 lazy init：`VoiceDialogBackendRegistry::find()` 第一次查询时会调用 `register_builtin_voice_backends()`。这样静态库构建时也不会因为对象文件没被链接进来而丢注册逻辑。

## 配置文件约定

`VoiceDialog` 会从连接配置中读取：

```json
{
  "voice_provider": "myapi"
}
```

其它字段归后端自己解释。

推荐新后端使用嵌套配置，避免多个后端字段冲突：

```json
{
  "voice_provider": "myapi",
  "myapi": {
    "api_key": "...",
    "endpoint": "wss://example.invalid/realtime",
    "model": "..."
  }
}
```

也可以使用扁平配置，但不推荐：

```json
{
  "voice_provider": "myapi",
  "api_key": "...",
  "endpoint": "wss://example.invalid/realtime"
}
```

## 最小实现骨架

下面是一个能编译但没有真实协议行为的 skeleton。它适合用来先打通目录、CMake、注册和配置路径。

```cpp
class MyApiSession : public voice_dialog::IVoiceDialogSession {
public:
    MyApiSession(boost::json::value &config,
                 voice_dialog::VoiceDialogSessionOptions options)
        : options_(std::move(options))
    {
        (void)config;
    }

    void run() override {}
    void stop() override {}
    std::string usage_report() const override { return {}; }

    void begin_backend_connection() override {}
    void end_backend_connection() override {}

    void begin_conversation(boost::json::value &session_config,
                            std::function<void()> on_user_barge_in) override
    {
        (void)session_config;
        on_user_barge_in_ = std::move(on_user_barge_in);
        if (!options_.hello_text.empty())
            send_greeting(options_.hello_text);
    }

    void end_conversation() override {}

    void send_greeting(std::string text) override
    {
        (void)text;
    }

    void send_microphone_frame(int16_t *pcm, size_t sample_count) override
    {
        (void)pcm;
        (void)sample_count;
    }

    void push_tts_text(bool first_chunk, bool last_chunk,
                       std::string text) override
    {
        (void)first_chunk;
        (void)last_chunk;
        (void)text;
    }

    void push_text_query(std::string text) override
    {
        (void)text;
    }

    void push_external_context(std::string context_text) override
    {
        (void)context_text;
    }

    void notify_drop_current_tts_sentence() override {}
    void notify_wake_word_detected(std::string keyword) override
    {
        (void)keyword;
    }

private:
    voice_dialog::VoiceDialogSessionOptions options_;
    std::function<void()> on_user_barge_in_;
};
```

真实后端应该逐步替换这些空实现：

- 连接服务商。
- 发送 start session 请求。
- 上传麦克风音频。
- 接收服务商事件。
- 触发 `on_tts_audio`、`on_user_speech_end`、`on_model_response`。
- 维护用量统计。

## 实现步骤清单

1. 创建 `include/voice_dialog/backends/<provider>/`。
2. 创建 `src/voice_dialog/backends/<provider>/`。
3. 新建 `<Provider>Session.hpp/.cpp`。
4. 继承并完整实现 `IVoiceDialogSession`。
5. 在 session 内保存 `VoiceDialogSessionOptions`。
6. 把服务商 TTS 音频转换为公共层期望的 PCM 字节流。
7. 把公共层传入的麦克风 PCM 转换成服务商上传请求。
8. 新建 `<provider>_voice_backend.hpp/.cpp`。
9. 实现 factory 和 `register_<provider>_voice_backend()`。
10. 在 `voice_dialog_registry.cpp` 注册后端。
11. 配置文件里写 `"voice_provider": "<provider>"`。
12. 编译。
13. 先运行 `awsome_doubao2 --help` 确认程序能链接启动。
14. 再用真实配置测试会话。

## 设计边界

- 不要让 provider 协议类型进入 `VoiceDialog.hpp`。
- 不要让主程序 include provider 的 protocol/transport/event processor。
- 不要使用全局变量构造函数自动注册后端。
- provider 私有 packet、event、callback 类型放在自己的 backend 目录里。
- 如果一个服务商不支持某个可选操作，可以空实现，但要确保不会破坏公共流程。
- 如果新服务商需要公共接口表达不了的能力，先认真扩展 `IVoiceDialogSession`，不要临时把 provider 类型泄漏到应用层。

## 小智后端注意事项

`xiaozhi.docx` 里的 WebSocket 协议要求：

- 客户端连接时携带 `Authorization`、`Protocol-Version`、`Device-Id`、`Client-Id` headers。
- 连接后发送 `hello` JSON。
- 开始语音交互时发送 `listen start` JSON。
- 结束监听时发送 `listen stop` JSON。
- 中止当前回复时发送 `abort` JSON。
- 上行麦克风音频和下行 TTS 音频都是 OPUS 二进制帧。

当前公共层传给后端的是 16 kHz mono int16 PCM，公共播放层也期望收到 int16 PCM。项目里还没有 OPUS 编解码器，所以小智后端目前不会把 PCM 伪装成 OPUS 发送，也不会把服务端 OPUS 直接塞给播放层；相关路径会打印日志并忽略音频帧。要让小智后端完整可用，需要在后端内部接入 OPUS 编码和解码，把公共层 PCM 与小智协议 OPUS 做双向转换。
