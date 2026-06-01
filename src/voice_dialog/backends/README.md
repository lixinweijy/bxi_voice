# 语音对话后端实现指南

这个目录只放具体厂商/API 的后端实现。公共应用层应该只依赖：

```cpp
#include "voice_dialog/VoiceDialog.hpp"
```

厂商协议、鉴权、传输连接、事件解析和重连细节都必须收敛在对应后端目录内。

## 目标结构

每个后端按真实职责拆分：

- `*BackendAdapter`：唯一实现 `voice_dialog::VoiceBackend` 的类，负责把统一命令方法转成厂商动作，并把厂商事件转成 `BackendEvent`。
- `*Transport`：WebSocket/HTTP 连接、收发帧、连接状态。
- `*ProtocolCodec`：厂商协议组包、解包、事件分类。
- `*SessionState`：一轮会话内状态、缓存、重连期间的临时数据。
- `*_config`：后端 typed config。JSON 只允许在配置读取、协议和 MCP 边界出现。

示例目录：

```text
src/voice_dialog/backends/myapi/
  MyApiBackendAdapter.hpp
  MyApiBackendAdapter.cpp
  MyApiProtocolCodec.hpp
  MyApiProtocolCodec.cpp
  MyApiSessionState.hpp
  myapi_transport.hpp
  myapi_transport.cpp
  myapi_config.hpp
  myapi_voice_backend.hpp
  myapi_voice_backend.cpp
```

## 后端接口

后端实现 `VoiceBackend`：

```cpp
class MyApiBackendAdapter : public voice_dialog::VoiceBackend {
public:
    void run() override;
    void stop() override;
    voice_dialog::BackendCapabilities capabilities() const override;
    void connect() override;
    void disconnect() override;
    void start_turn() override;
    void stop_turn() override;
    void send_audio(int16_t *pcm, size_t sample_count) override;
    void send_text(std::string text) override;
};
```

`VoiceBackend` 暴露明确命令方法，例如连接、开始/停止一轮对话、发送音频、发送文本、取消回复、唤醒词通知。后端不支持的能力不要假装支持；在 `capabilities()` 里只声明真实能力。公共层会在发送可选命令前做 capability 判断。

## 事件上报

后端只能通过 `BackendEventHandler` 往上报事件：

- `BackendEvent::tts_audio(bytes)`
- `BackendEvent::user_speech_end(text)`
- `BackendEvent::model_response(text)`
- `BackendEvent::user_barge_in()`
- `BackendEvent::status(text)`
- `BackendEvent::error(text)`

用户可见状态走 `Status` 事件到 CLI 打印。库内诊断日志使用统一 logging API，不直接写 `std::cout/std::cerr/printf`。

## Factory

每个后端提供一个 factory，把 `voice_provider` 映射到 adapter：

```cpp
class MyApiVoiceDialogFactory final : public voice_dialog::VoiceBackendFactory {
public:
    std::string backend_id() const override { return "myapi"; }

    std::shared_ptr<voice_dialog::VoiceBackend>
    create(voice_dialog::VoiceBackendConnectionConfig const &connection,
           voice_dialog::VoiceBackendTurnConfig const &turn,
           voice_dialog::VoiceBackendOptions options) override;
};
```

Factory 负责从类型擦除的 typed config value 取出自己的配置，然后构造 `MyApiBackendAdapter`。不要把运行期 `dynamic_cast`、原始 JSON 或 provider 分支泄漏到 adapter 之外。

每个后端还要在注册函数里注册 `VoiceBackendConfigParser`，负责把配置 JSON 读成自己的 typed config。`VoiceDialogConfig.cpp` 只负责读取公共配置并按 `voice_provider` 找 parser，不写 provider 分支。

## 边界规则

- 公共 `include/` 不暴露后端实现头。
- `VoiceDialogRuntime` 不 include 任何厂商协议头。
- 新增后端不修改 `VoiceDialog`、`AudioDevice`、播放队列、keepalive 或 CLI。
- 如果确实需要新增公共能力，先扩展 `VoiceBackend` / `BackendCapability` / `BackendEvent`，不要加 provider 专用接口。
