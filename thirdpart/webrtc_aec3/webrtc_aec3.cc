#include "webrtc_aec3.h"

#include <memory>
#include <optional>
#include <string>

#include "api/environment/environment_factory.h"
#include "api/field_trials_view.h"
#include "api/rtc_event_log/rtc_event_log.h"
#include "api/task_queue/task_queue_factory.h"
#include "modules/audio_processing/aec3/echo_canceller3.h"
#include "modules/audio_processing/agc2/input_volume_controller.h"
#include "modules/audio_processing/audio_buffer.h"
#include "modules/audio_processing/gain_controller2.h"
#include "modules/audio_processing/ns/noise_suppressor.h"
#include "rtc_base/checks.h"
#include "system_wrappers/include/clock.h"

namespace {

class EmptyFieldTrials final : public webrtc::FieldTrialsView {
 public:
  std::string Lookup(absl::string_view) const override { return {}; }
};

// The extracted AEC3/NS/AGC2 path does not create task queues. Keep a valid
// factory in Environment so the upstream API contract remains satisfied.
class UnusedTaskQueueFactory final : public webrtc::TaskQueueFactory {
 public:
  std::unique_ptr<webrtc::TaskQueueBase, webrtc::TaskQueueDeleter>
  CreateTaskQueue(absl::string_view, Priority) const override {
    RTC_CHECK_NOTREACHED();
    return nullptr;
  }
};

webrtc::Environment CreateMinimalEnvironment() {
  // These utilities are immutable/no-op and intentionally have process
  // lifetime. Environment stores non-owning pointers when raw setters are used.
  static const EmptyFieldTrials field_trials;
  static UnusedTaskQueueFactory task_queue_factory;
  static webrtc::RtcEventLogNull event_log;

  webrtc::EnvironmentFactory factory;
  factory.Set(&field_trials);
  factory.Set(webrtc::Clock::GetRealTimeClock());
  factory.Set(&task_queue_factory);
  factory.Set(&event_log);
  return factory.Create();
}

}  // namespace

namespace webrtc {

// The full upstream implementation also supplies default task queues, global
// field trials and owned utility storage. The extracted library always injects
// all four utilities, so only this small Create() implementation is needed.
Environment EnvironmentFactory::Create() const {
  RTC_CHECK(field_trials_ != nullptr);
  RTC_CHECK(clock_ != nullptr);
  RTC_CHECK(task_queue_factory_ != nullptr);
  RTC_CHECK(event_log_ != nullptr);
  return Environment(leaf_, field_trials_, clock_, task_queue_factory_,
                     event_log_);
}

}  // namespace webrtc

struct webrtc_aec3_entity_t {
  uint32_t options = 0;
  uint32_t samples_per_frame = 0;
  uint32_t clock_rate = 0;
  uint32_t channel_count = 0;
  uint32_t frame_length = 0;

  webrtc::Environment env;
  std::unique_ptr<webrtc::EchoControl> aec;
  std::unique_ptr<webrtc::NoiseSuppressor> ns;
  std::unique_ptr<webrtc::GainController2> agc;
  std::unique_ptr<webrtc::AudioBuffer> cap_buf;
  std::unique_ptr<webrtc::AudioBuffer> rend_buf;

  webrtc_aec3_entity_t(uint32_t rate,
                       uint32_t channels,
                       uint32_t samples,
                       uint32_t enabled_options)
      : options(enabled_options),
        samples_per_frame(samples),
        clock_rate(rate),
        channel_count(channels),
        frame_length(rate / 100),
        env(CreateMinimalEnvironment()) {}
};

int webrtc_aec3_create(void** pp_entity,
                       uint32_t clock_rate,
                       uint32_t channel_count,
                       uint32_t samples_per_frame,
                       uint32_t tail_ms,
                       uint32_t options) {
  if (!pp_entity || channel_count == 0 || samples_per_frame == 0) {
    return WEBRTC_AEC_ERROR_INVALID_ARGUMENT;
  }
  *pp_entity = nullptr;

  if (clock_rate != 16000 && clock_rate != 32000 && clock_rate != 48000) {
    return WEBRTC_AEC_ERROR_UNSUPPORT_CLOCK_RATE;
  }
  const uint32_t frame_length = clock_rate / 100;
  if (samples_per_frame % frame_length != 0) {
    return WEBRTC_AEC_ERROR_INVALID_ARGUMENT;
  }

  // AEC3 manages its filter length dynamically. Preserve the parameter for
  // source/ABI compatibility with the old wrapper.
  (void)tail_ms;

  auto entity = std::make_unique<webrtc_aec3_entity_t>(
      clock_rate, channel_count, samples_per_frame, options);

  entity->aec = std::make_unique<webrtc::EchoCanceller3>(
      entity->env, webrtc::EchoCanceller3Config(), std::nullopt, nullptr,
      clock_rate, channel_count, channel_count);

  entity->cap_buf = std::make_unique<webrtc::AudioBuffer>(
      clock_rate, channel_count, clock_rate, channel_count, clock_rate,
      channel_count);
  entity->rend_buf = std::make_unique<webrtc::AudioBuffer>(
      clock_rate, channel_count, clock_rate, channel_count, clock_rate,
      channel_count);

  if (options & WEBRTC_AEC_OPTION_USE_NOISE_SUPPRESSOR) {
    webrtc::NsConfig config;
    config.target_level = webrtc::NsConfig::SuppressionLevel::k12dB;
    entity->ns = std::make_unique<webrtc::NoiseSuppressor>(
        config, clock_rate, channel_count);
  }

  if (options & WEBRTC_AEC_OPTION_USE_GAIN_CONTROLLER) {
    webrtc::AudioProcessing::Config::GainController2 config;
    config.adaptive_digital.enabled = true;
    if (!webrtc::GainController2::Validate(config)) {
      return WEBRTC_AEC_ERROR_INVALID_ARGUMENT;
    }
    entity->agc = std::make_unique<webrtc::GainController2>(
        entity->env, config, webrtc::InputVolumeController::Config(),
        clock_rate, channel_count, true);
  }

  *pp_entity = entity.release();
  return WEBRTC_AEC_ERROR_SUCCESS;
}

int webrtc_aec3_destroy(void* p_entity) {
  if (!p_entity) {
    return WEBRTC_AEC_ERROR_INVALID_ARGUMENT;
  }
  delete static_cast<webrtc_aec3_entity_t*>(p_entity);
  return WEBRTC_AEC_ERROR_SUCCESS;
}

int webrtc_aec3_cancel_echo(void* p_entity,
                            int16_t* recv_frame,
                            const int16_t* play_frame) {
  auto* entity = static_cast<webrtc_aec3_entity_t*>(p_entity);
  if (!entity || !recv_frame || !play_frame) {
    return WEBRTC_AEC_ERROR_INVALID_ARGUMENT;
  }

  const webrtc::StreamConfig stream_config(entity->clock_rate,
                                            entity->channel_count);
  for (uint32_t i = 0; i < entity->samples_per_frame;
       i += entity->frame_length) {
    const uint32_t interleaved_offset = i * entity->channel_count;
    entity->cap_buf->CopyFrom(recv_frame + interleaved_offset, stream_config);
    entity->rend_buf->CopyFrom(play_frame + interleaved_offset, stream_config);

    if (entity->clock_rate > 16000) {
      entity->cap_buf->SplitIntoFrequencyBands();
      entity->rend_buf->SplitIntoFrequencyBands();
    }

    entity->aec->AnalyzeCapture(entity->cap_buf.get());
    entity->aec->AnalyzeRender(entity->rend_buf.get());

    if (entity->ns) {
      entity->ns->Analyze(*entity->cap_buf);
      entity->ns->Process(entity->cap_buf.get());
    }

    entity->aec->ProcessCapture(entity->cap_buf.get(), false);

    if (entity->agc) {
      entity->agc->Process(false, entity->cap_buf.get());
    }

    if (entity->clock_rate > 16000) {
      entity->cap_buf->MergeFrequencyBands();
    }

    entity->cap_buf->CopyTo(stream_config,
                            recv_frame + interleaved_offset);
  }

  return WEBRTC_AEC_ERROR_SUCCESS;
}
