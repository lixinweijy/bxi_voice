#include "webrtc_aec3.h"

#include <array>
#include <cstdint>

int main() {
  constexpr uint32_t kSampleRate = 48000;
  constexpr uint32_t kSamplesPerFrame = 480;
  void* entity = nullptr;
  const int result = webrtc_aec3_create(
      &entity, kSampleRate, 1, kSamplesPerFrame, 0,
      WEBRTC_AEC_OPTION_USE_NOISE_SUPPRESSOR |
          WEBRTC_AEC_OPTION_USE_GAIN_CONTROLLER);
  if (result != WEBRTC_AEC_ERROR_SUCCESS || entity == nullptr) {
    return 1;
  }

  std::array<int16_t, kSamplesPerFrame> capture{};
  std::array<int16_t, kSamplesPerFrame> render{};
  for (int i = 0; i < 20; ++i) {
    if (webrtc_aec3_cancel_echo(entity, capture.data(), render.data()) !=
        WEBRTC_AEC_ERROR_SUCCESS) {
      return 2;
    }
  }
  return webrtc_aec3_destroy(entity) == WEBRTC_AEC_ERROR_SUCCESS ? 0 : 3;
}
