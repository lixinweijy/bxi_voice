#include "VoiceDialogRuntime.hpp"

#include "VoiceBackendRegistry.hpp"
#include "TemperatureAlarmTone.hpp"
#include "mcp/McpPluginLoader.hpp"

#include <memory>
#include <ng-log/logging.h>
#include <stdexcept>
#include <utility>

namespace konodoki::voice_dialog
{

VoiceDialogRuntime::VoiceDialogRuntime(std::string config_file,
                                       VoiceDialogOptions options)
    : VoiceDialogRuntime(VoiceDialogConfigLoader().load(std::move(config_file)),
                         std::move(options))
{
}

VoiceDialogRuntime::VoiceDialogRuntime(std::string config_file,
                                       std::string session_file,
                                       VoiceDialogOptions options)
    : VoiceDialogRuntime(VoiceDialogConfigLoader().load(std::move(config_file),
                                                        std::move(session_file)),
                         std::move(options))
{
}

VoiceDialogRuntime::VoiceDialogRuntime(VoiceDialogLoadedConfig config,
                                       VoiceDialogOptions options)
    : config_(std::move(config))
    , status_cb_(std::move(options.status_cb))
    , audio_device_(kVoiceDialogPcmSampleRate, kVoiceDialogFrameSize, -1, true,
                    [this](bool isSpeech, AudioDeviceFrameType *micro,
                           size_t frameSize) {
                        handle_microphone_frame(isSpeech, micro, frameSize);
                    },
                    config_.wake_word,
                    [this](std::string keyword) {
                        if (backend_supports(BackendCapability::WakeWord)) {
                            backend_->wake_word(std::move(keyword));
                        }
                    },
                    config_.audio_device,
                    [this](std::string const &status) {
                        emit_status(status);
                    })
    , playback_(audio_device_)
    , tts_audio_(config_.tts_audio, playback_)
    , audio_keepalive_(config_.audio_keepalive.enabled,
                       config_.audio_keepalive.interval_ms,
                       static_cast<size_t>(
                           config_.audio_keepalive.frame_samples))
    , recording_(options.save_result, "wavs/result.wav")
{
    Initialize(std::move(options));
}

void VoiceDialogRuntime::Initialize(VoiceDialogOptions options)
{
    auto *factory =
        VoiceDialogBackendRegistry::instance().find(config_.backend_id);
    if (!factory) {
        LOG(ERROR) << "未注册的 voice_provider: " << config_.backend_id
                   << "（请在 VoiceDialogBackendRegistry 注册对应工厂）";
        throw std::runtime_error("unknown voice_provider: " +
                                 config_.backend_id);
    }

    VoiceBackendOptions vopts;
    auto custom_reply = std::move(options.custom_reply);
    auto response_cb = std::move(options.response_cb);
    vopts.wait_for_user = std::move(options.wait_for_user_cb);
    vopts.on_event =
        [this, custom_reply = std::move(custom_reply),
         response_cb = std::move(response_cb)](BackendEvent event) mutable {
            if (event.type == BackendEventType::UserSpeechEnd) {
                bool has_custom_reply = has_builtin_custom_reply(event.text);
                if (custom_reply) {
                    has_custom_reply |= custom_reply(event.text, *this);
                }
                if (has_custom_reply) {
                    if (backend_supports(BackendCapability::CancelResponse)) {
                        backend_->cancel_response();
                    }
                    playback_.clear();
                }
                return;
            }
            if (event.type == BackendEventType::ModelResponse) {
                emit_model_response(event.text);
                if (response_cb) {
                    response_cb(event.text);
                }
                return;
            }
            handle_backend_event(std::move(event));
        };
    vopts.hello_text = std::move(options.hello);
    vopts.mcp_tools = load_mcp_tools(config_.mcp,
                                     [this](std::string const &status) {
                                         emit_status(status);
                                     });
    vopts.mcp_tools.insert(vopts.mcp_tools.end(),
                           std::make_move_iterator(options.mcp_tools.begin()),
                           std::make_move_iterator(options.mcp_tools.end()));

    backend_ = factory->create(config_.backend_connection,
                               config_.backend_turn, std::move(vopts));
    backend_->connect();
    backend_->start_turn();
    audio_keepalive_.start([this](AudioDeviceFrameType *pcm,
                                  size_t sample_count) {
        if (backend_supports(BackendCapability::AudioInput)) {
            backend_->send_audio(pcm, sample_count);
        }
    });
    playback_.start();
}

void VoiceDialogRuntime::BeepAlarm()
{
    playback_.enqueue(make_temperature_alarm_tone());
}

void VoiceDialogRuntime::send_tts_text(bool first_chunk, bool last_chunk,
    std::string text)
{
    if (backend_supports(BackendCapability::TtsTextInput)) {
        backend_->send_tts_text(first_chunk, last_chunk, std::move(text));
    }
}

void VoiceDialogRuntime::send_text(std::string text)
{
    if (backend_supports(BackendCapability::TextInput)) {
        backend_->send_text(std::move(text));
    }
}

void VoiceDialogRuntime::send_external_context(std::string text)
{
    if (backend_supports(BackendCapability::ExternalContext)) {
        backend_->send_external_context(std::move(text));
    }
}

void VoiceDialogRuntime::handle_backend_event(BackendEvent event)
{
    switch (event.type) {
    case BackendEventType::TtsAudio:
        tts_audio_.handle_audio(event.audio);
        break;
    case BackendEventType::UserBargeIn:
        playback_.clear();
        break;
    case BackendEventType::Status:
        emit_status(event.text);
        break;
    case BackendEventType::Error:
        emit_status(event.text);
        LOG(ERROR) << event.text;
        break;
    case BackendEventType::UserSpeechEnd:
    case BackendEventType::ModelResponse:
        break;
    }
}

bool VoiceDialogRuntime::has_builtin_custom_reply(
    const std::string &user_query)
{
    (void)user_query;
    return false;
}

void VoiceDialogRuntime::emit_model_response(
    const std::string &model_response)
{
    (void)model_response;
}

void VoiceDialogRuntime::emit_status(std::string const &status)
{
    if (status_cb_) {
        status_cb_(status);
    }
}

void VoiceDialogRuntime::handle_microphone_frame(
    bool is_speech, AudioDeviceFrameType *micro, size_t frame_size)
{
    if (backend_ == nullptr)
        return;
    if (!speech_upload_gate_.should_upload(is_speech)) {
        return;
    }
    recording_.write(micro, frame_size);
    backend_->send_audio(micro, frame_size);
    audio_keepalive_.notify_audio_uploaded();
}

bool VoiceDialogRuntime::backend_supports(BackendCapability capability) const
{
    return backend_ &&
           backend_has_capability(backend_->capabilities(), capability);
}

void VoiceDialogRuntime::Run()
{
    backend_->run();
}

void VoiceDialogRuntime::Stop()
{
    bool expected = false;
    if (!stopped_.compare_exchange_strong(expected, true)) {
        return;
    }

    audio_keepalive_.stop();
    playback_.stop();
    if (backend_) {
        backend_->stop_turn();
        backend_->disconnect();
        backend_->stop();
    }
}

VoiceDialogRuntime::~VoiceDialogRuntime()
{
    Stop();
}

} // namespace konodoki::voice_dialog
