/***
 * @Author: konodoki 1326898804@qq.com
 * @Date: 2026-03-02 13:16:44
 * @LastEditors: konodoki 1326898804@qq.com
 * @LastEditTime: 2026-03-02 17:57:18
 * @FilePath: /bxi-voice/src/AudioDevice.cpp
 * @Description:
 * @
 * @Copyright (c) 2026 by konodoki, All Rights Reserved.
 */
#include "AudioDevice.hpp"
#include "portaudio.h"
#include "webrtc/vad/webrtc_vad.hpp"
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstdio>
#include <cstring>
#include <functional>
#include <filesystem>
#include <ng-log/logging.h>
#include <sstream>
#include <stdexcept>
#include <thread>
#include "webrtc_aec3.h"
#include "webrtc/webrtc.hpp"
#include <utility>
#ifdef AWSOME_WITH_SHERPA_ONNX
#include <sherpa-onnx/c-api/c-api.h>
#endif
namespace konodoki
{

namespace
{
constexpr int kAudioDeviceSampleRate = 16000;
constexpr int kFallbackLoopbackDelayMs = 200;

bool is_supported_vad_frame_size(int sample_rate, int frame_size)
{
    return frame_size == sample_rate / 100 || frame_size == sample_rate / 50 ||
           frame_size == sample_rate * 3 / 100;
}

struct AudioLevel {
    int peak{};
    int avg_abs{};
};

AudioLevel compute_audio_level(std::vector<AudioDeviceFrameType> const &pcm)
{
    AudioLevel level;
    if (pcm.empty())
        return level;

    int64_t sum = 0;
    for (auto sample : pcm) {
        int value = sample < 0 ? -static_cast<int>(sample) :
                                 static_cast<int>(sample);
        if (value > level.peak)
            level.peak = value;
        sum += value;
    }
    level.avg_abs = static_cast<int>(sum / static_cast<int64_t>(pcm.size()));
    return level;
}

void subtract_saturating(std::atomic<size_t> &value, size_t amount)
{
    size_t current = value.load(std::memory_order_relaxed);
    while (current > 0) {
        size_t next = current > amount ? current - amount : 0;
        if (value.compare_exchange_weak(current, next,
                                        std::memory_order_relaxed,
                                        std::memory_order_relaxed)) {
            return;
        }
    }
}
} // namespace

int PortAudioGuard::count_ = 0;
std::mutex PortAudioGuard::mutex_;

PortAudioGuard::PortAudioGuard()
{
    std::lock_guard<std::mutex> lock(mutex_);
    if (count_ == 0) {
        std::fputs("[AudioDevice] 正在初始化 PortAudio\n", stderr);
        std::fflush(stderr);
        PaError err = Pa_Initialize();
        if (err != paNoError) {
            throw std::runtime_error(std::string("PortAudio 初始化失败: ") +
                                     Pa_GetErrorText(err));
        }
        std::fputs("[AudioDevice] PortAudio 初始化完成\n", stderr);
        std::fflush(stderr);
    }
    ++count_;
}

PortAudioGuard::~PortAudioGuard()
{
    std::lock_guard<std::mutex> lock(mutex_);
    --count_;
    if (count_ == 0) {
        Pa_Terminate();
    }
}

class WakeWordDetector {
public:
    WakeWordDetector(WakeWordConfig config, AudioDeviceStatusCb status_cb)
        : config_(std::move(config))
        , status_cb_(std::move(status_cb))
    {
        if (!config_.enabled)
            return;
        if (config_.engine != "sherpa_onnx") {
            LOG(ERROR) << "不支持的唤醒词引擎: " << config_.engine;
            return;
        }
#ifdef AWSOME_WITH_SHERPA_ONNX
        init_sherpa();
#else
        LOG(ERROR) << "已配置唤醒词，但当前构建未启用 sherpa-onnx；"
                      "请把 sherpa-onnx 放到 thirdpart/sherpa-onnx 后重新 cmake";
#endif
    }

    ~WakeWordDetector()
    {
#ifdef AWSOME_WITH_SHERPA_ONNX
        if (stream_) {
            SherpaOnnxDestroyOnlineStream(stream_);
            stream_ = nullptr;
        }
        if (spotter_) {
            SherpaOnnxDestroyKeywordSpotter(spotter_);
            spotter_ = nullptr;
        }
#endif
    }

    bool enabled() const noexcept
    {
        return enabled_;
    }

    std::string const &last_keyword() const noexcept
    {
        return last_keyword_;
    }

    bool accept(AudioDeviceFrameType const *pcm, size_t sample_count)
    {
        if (!enabled_ || !pcm || sample_count == 0)
            return false;

#ifdef AWSOME_WITH_SHERPA_ONNX
        float_pcm_.resize(sample_count);
        for (size_t i = 0; i < sample_count; ++i)
            float_pcm_[i] = static_cast<float>(pcm[i]) / 32768.0f;

        SherpaOnnxOnlineStreamAcceptWaveform(
            stream_, config_.sample_rate, float_pcm_.data(),
            static_cast<int32_t>(float_pcm_.size()));
        while (SherpaOnnxIsKeywordStreamReady(spotter_, stream_))
            SherpaOnnxDecodeKeywordStream(spotter_, stream_);

        auto *result = SherpaOnnxGetKeywordResult(spotter_, stream_);
        bool detected = false;
        if (result && result->keyword && std::strlen(result->keyword) > 0) {
            last_keyword_ = result->keyword;
            detected = true;
        }
        if (result)
            SherpaOnnxDestroyKeywordResult(result);

        if (detected)
            SherpaOnnxResetKeywordStream(spotter_, stream_);
        return detected;
#else
        return false;
#endif
    }

    void reset()
    {
#ifdef AWSOME_WITH_SHERPA_ONNX
        if (enabled_)
            SherpaOnnxResetKeywordStream(spotter_, stream_);
#endif
        last_keyword_.clear();
    }

private:
#ifdef AWSOME_WITH_SHERPA_ONNX
    void init_sherpa()
    {
        if (config_.encoder.empty() || config_.decoder.empty() ||
            config_.joiner.empty() || config_.tokens.empty()) {
            LOG(ERROR) << "wake_word requires encoder, decoder, joiner and tokens";
            emit_status("唤醒词配置不完整，已禁用唤醒词检测");
            return;
        }
        if (config_.keywords_file.empty() && config_.keywords.empty()) {
            LOG(ERROR) << "wake_word requires keywords_file or keywords";
            emit_status("唤醒词内容为空，已禁用唤醒词检测");
            return;
        }

        for (auto const &model : {
                 std::pair<char const *, std::string const &>{ "encoder",
                                                               config_.encoder },
                 { "decoder", config_.decoder },
                 { "joiner", config_.joiner },
                 { "tokens", config_.tokens },
             }) {
            if (!std::filesystem::is_regular_file(model.second)) {
                std::ostringstream oss;
                oss << "唤醒词模型文件不存在，已禁用唤醒词检测: "
                    << model.first << "=" << model.second;
                LOG(ERROR) << oss.str();
                emit_status(oss.str());
                return;
            }
        }
        if (!config_.keywords_file.empty() &&
            !std::filesystem::is_regular_file(config_.keywords_file)) {
            std::ostringstream oss;
            oss << "唤醒词文件不存在，已禁用唤醒词检测: "
                << config_.keywords_file;
            LOG(ERROR) << oss.str();
            emit_status(oss.str());
            return;
        }

        SherpaOnnxKeywordSpotterConfig config;
        std::memset(&config, 0, sizeof(config));
        config.feat_config.sample_rate = config_.sample_rate;
        config.feat_config.feature_dim = config_.feature_dim;
        config.model_config.transducer.encoder = config_.encoder.c_str();
        config.model_config.transducer.decoder = config_.decoder.c_str();
        config.model_config.transducer.joiner = config_.joiner.c_str();
        config.model_config.tokens = config_.tokens.c_str();
        config.model_config.provider = config_.onnx_provider.c_str();
        config.model_config.num_threads = config_.num_threads;
        config.model_config.debug = config_.debug ? 1 : 0;
        if (!config_.model_type.empty())
            config.model_config.model_type = config_.model_type.c_str();
        config.max_active_paths = config_.max_active_paths;
        config.num_trailing_blanks = config_.num_trailing_blanks;
        config.keywords_score = config_.keywords_score;
        config.keywords_threshold = config_.keywords_threshold;
        if (!config_.keywords_file.empty())
            config.keywords_file = config_.keywords_file.c_str();
        if (!config_.keywords.empty()) {
            config.keywords_buf = config_.keywords.c_str();
            config.keywords_buf_size =
                static_cast<int32_t>(config_.keywords.size());
        }

        spotter_ = SherpaOnnxCreateKeywordSpotter(&config);
        if (!spotter_) {
            LOG(ERROR) << "failed to create sherpa-onnx keyword spotter";
            emit_status("Sherpa-ONNX 唤醒词检测初始化失败，已禁用");
            return;
        }

        stream_ = SherpaOnnxCreateKeywordStream(spotter_);
        if (!stream_) {
            LOG(ERROR) << "failed to create sherpa-onnx keyword stream";
            emit_status("Sherpa-ONNX 唤醒词流初始化失败，已禁用");
            SherpaOnnxDestroyKeywordSpotter(spotter_);
            spotter_ = nullptr;
            return;
        }

        enabled_ = true;
        std::ostringstream oss;
        oss << "sherpa-onnx 唤醒词检测已启用: provider="
            << config_.onnx_provider
            << " sample_rate=" << config_.sample_rate
            << " feature_dim=" << config_.feature_dim
            << " keywords_file=" << config_.keywords_file;
        emit_status(oss.str());
    }
#endif

    void emit_status(std::string status) const
    {
        if (status_cb_) {
            status_cb_(status);
        }
    }

    WakeWordConfig config_;
    AudioDeviceStatusCb status_cb_;
    bool enabled_{ false };
    std::string last_keyword_;
    std::vector<float> float_pcm_;
#ifdef AWSOME_WITH_SHERPA_ONNX
    const SherpaOnnxKeywordSpotter *spotter_{ nullptr };
    const SherpaOnnxOnlineStream *stream_{ nullptr };
#endif
};
PaDeviceIndex AudioDevice::findDeviceByName(const char *targetDeviceName,
                                            PaHostApiIndex preferredHostApi)
{
    int numDevices = Pa_GetDeviceCount();
    if (numDevices < 0) {
        return paNoDevice;
    }

    emit_status(std::string("正在查找设备: ") + targetDeviceName);

    for (PaDeviceIndex i = 0; i < numDevices; i++) {
        const PaDeviceInfo *deviceInfo = Pa_GetDeviceInfo(i);
        if (deviceInfo == NULL)
            continue;

        // 检查名字是否包含
        if (strstr(deviceInfo->name, targetDeviceName) != NULL) {
            if (preferredHostApi >= 0) {
                const PaHostApiInfo *hostApiInfo =
                    Pa_GetHostApiInfo(deviceInfo->hostApi);
                if (hostApiInfo && hostApiInfo->type == preferredHostApi) {
                    std::ostringstream oss;
                    oss << "匹配到设备(优先 API): [" << i << "] "
                        << deviceInfo->name << " (API: "
                        << hostApiInfo->name << ")";
                    emit_status(oss.str());
                    return i;
                }
            }
            std::ostringstream oss;
            oss << "匹配到设备: [" << i << "] " << deviceInfo->name;
            emit_status(oss.str());
            return i;
        }
    }

    LOG(WARNING) << "未找到设备: " << targetDeviceName;
    return paNoDevice;
}

PaError AudioDevice::openStreamByName(const char *inputDeviceName,
                                      const char *outputDeviceName,
                                      PaStream **stream, int sampleRate,
                                      int framesPerBuffer, int numChannels,
                                      PaStreamCallback cb, void *userdata)
{
    PaError err;
    PaStreamParameters inputParams, outputParams;
    PaStreamParameters *inputParamsPtr = NULL;
    PaStreamParameters *outputParamsPtr = NULL;
    
    if (stream == NULL) {
        return paBadStreamPtr;
    }

    bool useDefaultInput = false;
    bool useDefaultOutput = false;
    bool foundAnyDevice = false;

    auto pulse_default_device = [](bool input) -> PaDeviceIndex {
        const PaHostApiIndex pulse_host =
            Pa_HostApiTypeIdToHostApiIndex(paPulseAudio);
        if (pulse_host < 0)
            return paNoDevice;
        const PaHostApiInfo *host_info = Pa_GetHostApiInfo(pulse_host);
        if (!host_info)
            return paNoDevice;
        return input ? host_info->defaultInputDevice :
                       host_info->defaultOutputDevice;
    };
    auto requests_pulse = [](const char *name) {
        return name && std::string(name) == "pulse";
    };
    auto requests_system_default = [](const char *name) {
        return name && std::string(name) == "default";
    };

    // 处理输入设备
    if (inputDeviceName != NULL && strlen(inputDeviceName) > 0) {
        memset(&inputParams, 0, sizeof(PaStreamParameters));
        PaDeviceIndex devIndex = requests_pulse(inputDeviceName) ?
                                     pulse_default_device(true) :
                                 requests_system_default(inputDeviceName) ?
                                     Pa_GetDefaultInputDevice() :
                                     findDeviceByName(inputDeviceName, -1);
        
        if (devIndex != paNoDevice) {
            const PaDeviceInfo *devInfo = Pa_GetDeviceInfo(devIndex);
            
            // 检查设备是否支持输入
            if (devInfo->maxInputChannels > 0) {
                inputParams.device = devIndex;
                inputParams.channelCount = std::min(numChannels, devInfo->maxInputChannels);
                inputParams.sampleFormat = paInt16;
                inputParams.suggestedLatency = devInfo->defaultLowInputLatency;
                inputParams.hostApiSpecificStreamInfo = NULL;
                inputParamsPtr = &inputParams;
                foundAnyDevice = true;
                std::ostringstream oss;
                const PaHostApiInfo *hostInfo =
                    Pa_GetHostApiInfo(devInfo->hostApi);
                oss << "输入设备: [" << devIndex << "] "
                    << devInfo->name
                    << " (API: " << (hostInfo ? hostInfo->name : "unknown")
                    << ", 输入通道: " << inputParams.channelCount
                    << ", 延迟: " << inputParams.suggestedLatency
                    << ")";
                emit_status(oss.str());
            } else {
                LOG(WARNING) << "设备 " << inputDeviceName
                             << " 不支持输入，将使用默认输入设备";
                useDefaultInput = true;
            }
        } else {
            LOG(WARNING) << "未找到输入设备 " << inputDeviceName
                         << "，将使用默认输入设备";
            useDefaultInput = true;
        }
    } else {
        useDefaultInput = true;
    }
    
    // 处理输出设备
    if (outputDeviceName != NULL && strlen(outputDeviceName) > 0) {
        memset(&outputParams, 0, sizeof(PaStreamParameters));
        PaDeviceIndex devIndex = requests_pulse(outputDeviceName) ?
                                     pulse_default_device(false) :
                                 requests_system_default(outputDeviceName) ?
                                     Pa_GetDefaultOutputDevice() :
                                     findDeviceByName(outputDeviceName, -1);
        
        if (devIndex != paNoDevice) {
            const PaDeviceInfo *devInfo = Pa_GetDeviceInfo(devIndex);
            
            // 检查设备是否支持输出
            if (devInfo->maxOutputChannels > 0) {
                outputParams.device = devIndex;
                outputParams.channelCount = std::min(numChannels, devInfo->maxOutputChannels);
                outputParams.sampleFormat = paInt16;
                outputParams.suggestedLatency = devInfo->defaultLowOutputLatency;
                outputParams.hostApiSpecificStreamInfo = NULL;
                outputParamsPtr = &outputParams;
                foundAnyDevice = true;
                std::ostringstream oss;
                const PaHostApiInfo *hostInfo =
                    Pa_GetHostApiInfo(devInfo->hostApi);
                oss << "输出设备: [" << devIndex << "] "
                    << devInfo->name
                    << " (API: " << (hostInfo ? hostInfo->name : "unknown")
                    << ", 输出通道: " << outputParams.channelCount
                    << ", 延迟: " << outputParams.suggestedLatency
                    << ")";
                emit_status(oss.str());
            } else {
                LOG(WARNING) << "设备 " << outputDeviceName
                             << " 不支持输出，将使用默认输出设备";
                useDefaultOutput = true;
            }
        } else {
            LOG(WARNING) << "未找到输出设备 " << outputDeviceName
                         << "，将使用默认输出设备";
            useDefaultOutput = true;
        }
    } else {
        useDefaultOutput = true;
    }

    const bool openDefaults =
        useDefaultInput || useDefaultOutput || !foundAnyDevice;
    int inputChannels = inputDeviceName ? numChannels : 0;
    int outputChannels = outputDeviceName ? numChannels : 0;
    int maxInputChannels = inputChannels;
    int maxOutputChannels = outputChannels;

    if (openDefaults) {
        const PaDeviceIndex defaultInput = Pa_GetDefaultInputDevice();
        const PaDeviceIndex defaultOutput = Pa_GetDefaultOutputDevice();
        const PaDeviceInfo *defaultInputInfo =
            defaultInput == paNoDevice ? nullptr : Pa_GetDeviceInfo(defaultInput);
        const PaDeviceInfo *defaultOutputInfo = defaultOutput == paNoDevice ?
                                                    nullptr :
                                                    Pa_GetDeviceInfo(defaultOutput);
        maxInputChannels = defaultInputInfo ? defaultInputInfo->maxInputChannels : 0;
        maxOutputChannels = defaultOutputInfo ? defaultOutputInfo->maxOutputChannels : 0;
        if (inputDeviceName && defaultInputInfo) {
            std::ostringstream oss;
            oss << "默认输入设备: [" << defaultInput << "] "
                << defaultInputInfo->name << " (最大输入通道: "
                << maxInputChannels << ")";
            emit_status(oss.str());
        }
        if (outputDeviceName && defaultOutputInfo) {
            std::ostringstream oss;
            oss << "默认输出设备: [" << defaultOutput << "] "
                << defaultOutputInfo->name << " (最大输出通道: "
                << maxOutputChannels << ")";
            emit_status(oss.str());
        }
    } else {
        maxInputChannels = inputParamsPtr ?
                               Pa_GetDeviceInfo(inputParamsPtr->device)->maxInputChannels :
                               0;
        maxOutputChannels = outputParamsPtr ?
                                Pa_GetDeviceInfo(outputParamsPtr->device)->maxOutputChannels :
                                0;
    }

    auto channel_candidates = [](int requested, int maximum) {
        std::vector<int> result;
        auto add = [&result, maximum](int channels) {
            if (channels >= 0 && channels <= maximum &&
                std::find(result.begin(), result.end(), channels) == result.end()) {
                result.push_back(channels);
            }
        };
        if (requested == 0) {
            result.push_back(0);
            return result;
        }
        add(requested); // 优先保持内部单声道格式。
        add(2);         // 常见声卡原生格式。
        add(maximum);   // 最后尝试设备声明的原生最大声道数。
        return result;
    };

    const auto inputCandidates =
        channel_candidates(inputChannels, maxInputChannels);
    const auto outputCandidates =
        channel_candidates(outputChannels, maxOutputChannels);
    err = paInvalidChannelCount;
    for (int candidateInput : inputCandidates) {
        for (int candidateOutput : outputCandidates) {
            PaStreamParameters candidateInputParams{};
            PaStreamParameters candidateOutputParams{};
            PaStreamParameters *candidateInputPtr = nullptr;
            PaStreamParameters *candidateOutputPtr = nullptr;
            if (!openDefaults) {
                if (inputParamsPtr) {
                    candidateInputParams = *inputParamsPtr;
                    candidateInputParams.channelCount = candidateInput;
                    candidateInputPtr = &candidateInputParams;
                }
                if (outputParamsPtr) {
                    candidateOutputParams = *outputParamsPtr;
                    candidateOutputParams.channelCount = candidateOutput;
                    candidateOutputPtr = &candidateOutputParams;
                }
            }

            *stream = nullptr;
            if (openDefaults) {
                err = Pa_OpenDefaultStream(stream, candidateInput,
                                           candidateOutput, paInt16, sampleRate,
                                           framesPerBuffer, cb, userdata);
            } else {
                err = Pa_OpenStream(stream, candidateInputPtr,
                                    candidateOutputPtr, sampleRate,
                                    framesPerBuffer, paNoFlag, cb, userdata);
            }
            if (err == paNoError) {
                _input_channels = candidateInput;
                _output_channels = candidateOutput;
                std::ostringstream oss;
                oss << "PortAudio 声道协商成功: 输入=" << candidateInput
                    << "，输出=" << candidateOutput
                    << "，采样率=" << sampleRate;
                emit_status(oss.str());
                break;
            }
        }
        if (err == paNoError)
            break;
    }

    if (err != paNoError) {
        LOG(ERROR) << "打开流失败: " << Pa_GetErrorText(err);
    } else {
        std::ostringstream oss;
        oss << "成功打开流 (采样率: " << sampleRate
            << " Hz, 输入通道: " << _input_channels
            << ", 输出通道: " << _output_channels
            << ", 缓冲: " << framesPerBuffer << " frames)";
        emit_status(oss.str());
    }

    return err;
}

AudioDevice::AudioDevice(int SampleRate, int FrameSize, int DelayMs,
                         bool AecEnable, AecMicroCb aec_cb,
                         WakeWordConfig wake_word_config,
                         WakeWordDetectedCb wake_word_detected_cb,
                         AudioDeviceConfig audio_device_config,
                         AudioDeviceStatusCb status_cb)
    : audio_guard_()
    , _SampleRate(SampleRate)
    , _FrameSize(FrameSize)
    , _DelayMs(DelayMs)
    , stream(nullptr)
    , _speaker_rb(10)
    , _aec_enable(AecEnable)
    , aec3_config(nullptr)
    , _aec_micro_cb(aec_cb)
    , _wake_word_detected_cb(std::move(wake_word_detected_cb))
    , _status_cb(std::move(status_cb))
    , _vad(nullptr)
    , _wake_word_config(std::move(wake_word_config))
    , _audio_device_config(std::move(audio_device_config))
{
    emit_status("AudioDevice 构造开始，正在检测音频设备");
    if (_SampleRate != kAudioDeviceSampleRate) {
        throw std::invalid_argument(
            "AudioDevice 固定支持 16000Hz PCM；后端输入/输出请在后端或公共层重采样");
    }
    if (!is_supported_vad_frame_size(_SampleRate, _FrameSize)) {
        throw std::invalid_argument(
            "AudioDevice FrameSize 必须是 WebRTC VAD 支持的 10/20/30ms 帧");
    }
    if (_wake_word_config.enabled &&
        _wake_word_config.sample_rate != _SampleRate) {
        throw std::invalid_argument(
            "wake_word.sample_rate 必须和 AudioDevice 内部采样率一致");
    }

    //获取默认麦克风
    if (_DelayMs == -1) {
        const PaDeviceIndex input_index = Pa_GetDefaultInputDevice();
        const PaDeviceIndex output_index = Pa_GetDefaultOutputDevice();
        const PaDeviceInfo *micro =
            input_index == paNoDevice ? nullptr : Pa_GetDeviceInfo(input_index);
        const PaDeviceInfo *speaker = output_index == paNoDevice ?
                                          nullptr :
                                          Pa_GetDeviceInfo(output_index);
        if (micro && speaker) {
            const double min_latency = micro->defaultLowInputLatency +
                                       speaker->defaultLowOutputLatency;
            const double max_latency = micro->defaultHighInputLatency +
                                       speaker->defaultHighOutputLatency;
            std::ostringstream oss;
            oss << "估计环路总延迟为: " << min_latency << " ~ "
                << max_latency << " 秒";
            emit_status(oss.str());
            _DelayMs = static_cast<int>((min_latency + max_latency) * 500.0);
        } else {
            _DelayMs = kFallbackLoopbackDelayMs;
            std::ostringstream oss;
            oss << "无法读取 PortAudio 默认输入/输出设备信息，环路延迟回退为 "
                << _DelayMs << " ms"
                << " (default_input=" << input_index
                << ", default_output=" << output_index << ")";
            LOG(WARNING) << oss.str();
            emit_status(oss.str());
        }
    }
    const int max_delay_ms =
        (_SampleRate - _FrameSize) * 1000 / _SampleRate;
    if (_DelayMs < 0 || _DelayMs > max_delay_ms) {
        const int requested_delay_ms = _DelayMs;
        _DelayMs = std::clamp(_DelayMs, 0, max_delay_ms);
        LOG(WARNING) << "AEC 延迟 " << requested_delay_ms
                     << " ms 超出有效范围，已限制为 " << _DelayMs
                     << " ms";
    }
    //创建音频流
    int err;
    err = openStreamByName(_audio_device_config.input_device_name.c_str(),
                           _audio_device_config.output_device_name.c_str(),
                           &stream, _SampleRate, _FrameSize, 1,
                           &AudioDevice::paCallback, this);
    if (err != paNoError) {
        LOG(ERROR) << "打开音频流失败: " << Pa_GetErrorText(err);
    }
    _speaker_buf = std::shared_ptr<AudioDeviceFrameType[]>(
        new AudioDeviceFrameType[_FrameSize]);
    _speaker_ref_buf = std::shared_ptr<AudioDeviceFrameType[]>(
        new AudioDeviceFrameType[_SampleRate]());
    //创建aec
    if (_aec_enable) {
        emit_status("正在初始化 WebRTC AEC3");
        const int echo_option = WEBRTC_AEC_OPTION_USE_NOISE_SUPPRESSOR |
                                WEBRTC_AEC_OPTION_USE_GAIN_CONTROLLER;
        const int ret = webrtc_aec3_create(&aec3_config, _SampleRate, 1,
                                           _FrameSize, 512, echo_option);
        if (ret != WEBRTC_AEC_ERROR_SUCCESS || !aec3_config) {
            LOG(ERROR) << "webrtc_aec3_create error: " << ret;
            emit_status("WebRTC AEC3 初始化失败，已禁用回声消除");
            _aec_enable = false;
            aec3_config = nullptr;
        } else {
            emit_status("WebRTC AEC3 初始化完成");
        }
    }
    //人声检测
    _vad = webrtc::WebRtcVad_Create();
    if (_vad == nullptr) {
        LOG(ERROR) << "create vad failed";
    } else if (WebRtcVad_Init(reinterpret_cast<webrtc::VadInst *>(_vad)) ==
                   -1 ||
               WebRtcVad_set_mode(
                   reinterpret_cast<webrtc::VadInst *>(_vad), 3) == -1) {
        LOG(ERROR) << "vad init failed";
        WebRtcVad_Free(reinterpret_cast<webrtc::VadInst *>(_vad));
        _vad = nullptr;
    }

    if (_wake_word_config.enabled) {
        _wake_word_detector =
            std::make_unique<WakeWordDetector>(_wake_word_config,
                                               _status_cb);
        _wake_preroll_max_frames =
            std::max(1, _wake_word_config.preroll_ms * _SampleRate /
                            (1000 * _FrameSize));
        _wake_speaker_idle_timeout_frames =
            std::max(1, _wake_word_config.speaker_idle_timeout_ms *
                            _SampleRate / (1000 * _FrameSize));
        if (_wake_word_config.debug) {
            std::ostringstream oss;
            oss << "[唤醒词调试] enabled="
                << (_wake_word_detector &&
                    _wake_word_detector->enabled())
                << " gate_callback=" << _wake_word_config.gate_callback
                << " preroll_frames=" << _wake_preroll_max_frames
                << " speaker_idle_timeout_frames="
                << _wake_speaker_idle_timeout_frames;
            emit_status(oss.str());
        }
    }

    aec_worker_ = std::thread([this]() { aec_worker_loop(); });

    if (stream) {
        err = Pa_StartStream(stream);
        if (err != paNoError) {
            LOG(ERROR) << "启动音频流失败: " << Pa_GetErrorText(err);
        }
    }
}
AudioDevice::~AudioDevice()
{
    if (stream) {
        Pa_StopStream(stream);
        Pa_CloseStream(stream);
    }
    stop_aec_worker();
    if (aec3_config) {
        webrtc_aec3_destroy(aec3_config);
        aec3_config = nullptr;
    }
    if (_vad) {
        WebRtcVad_Free(reinterpret_cast<webrtc::VadInst *>(_vad));
        _vad = nullptr;
    }
}
int AudioDevice::paCallback(const void *inputBuffer, void *outputBuffer,
                            unsigned long framesPerBuffer,
                            const PaStreamCallbackTimeInfo *timeInfo,
                            PaStreamCallbackFlags statusFlags, void *userData)
{
    return ((AudioDevice *)userData)
        ->audio_cb(inputBuffer, outputBuffer, framesPerBuffer, timeInfo,
                   statusFlags);
}
int AudioDevice::audio_cb(const void *inputBuffer, void *outputBuffer,
                          unsigned long framesPerBuffer,
                          const PaStreamCallbackTimeInfo *timeInfo,
                          PaStreamCallbackFlags statusFlags)
{
    AudioDeviceFrameType *in = (AudioDeviceFrameType *)inputBuffer;
    AudioDeviceFrameType *out = (AudioDeviceFrameType *)outputBuffer;
    if (!out) {
        LOG(ERROR) << "PortAudio 回调没有输出缓冲区，终止音频流";
        return paAbort;
    }
    if (!in) {
        if (!missing_input_logged_.exchange(true)) {
            LOG(WARNING) << "PortAudio 回调没有输入缓冲区；麦克风本帧使用静音，扬声器继续播放";
        }
    }
    //判断播放队列有没有东西
    size_t frames_to_read = 0;
    {
        std::lock_guard<std::mutex> lock(speaker_rb_mtx_);
        frames_to_read = std::min(static_cast<size_t>(framesPerBuffer),
                                  _speaker_rb.readable());
        if (frames_to_read > 0) {
            _speaker_rb.read(_speaker_buf.get(), frames_to_read);
        }
    }
    if (frames_to_read > 0) {
        subtract_saturating(_speaker_buffered_frames, frames_to_read);
        if (frames_to_read < framesPerBuffer) {
            memset(_speaker_buf.get() + frames_to_read, 0,
                   (framesPerBuffer - frames_to_read) *
                       sizeof(AudioDeviceFrameType));
        }
        if (_output_channels == 1) {
            memcpy(out, _speaker_buf.get(),
                   framesPerBuffer * sizeof(AudioDeviceFrameType));
        } else {
            for (size_t frame = 0; frame < framesPerBuffer; ++frame) {
                for (int channel = 0; channel < _output_channels; ++channel) {
                    out[frame * _output_channels + channel] =
                        _speaker_buf.get()[frame];
                }
            }
        }
        if (!speaker_callback_logged_.exchange(true)) {
            int peak = 0;
            for (size_t i = 0; i < frames_to_read; ++i) {
                peak = std::max(peak, std::abs(static_cast<int>(out[i])));
            }
            LOG(INFO) << "PortAudio 首次取得扬声器 PCM: samples="
                      << frames_to_read << ", peak=" << peak
                      << ", output_channels=" << _output_channels
                      << ", callback_flags=" << statusFlags;
        }
        // 消费后通知，让写入线程检查水位
        play_cv_.notify_one();
    } else {
        memset(_speaker_buf.get(), 0,
               sizeof(AudioDeviceFrameType) * framesPerBuffer);
        memset(out, 0, sizeof(AudioDeviceFrameType) * framesPerBuffer *
                           _output_channels);
        // 缓冲区空了也通知，让写入线程可以继续填充
        play_cv_.notify_one();
    }
    //存储1秒内的所有播放过的声音，用于回声消除
    memcpy(_speaker_ref_buf.get(), _speaker_ref_buf.get() + framesPerBuffer,
           (_SampleRate - framesPerBuffer) * sizeof(AudioDeviceFrameType));
    memcpy(_speaker_ref_buf.get() + _SampleRate - framesPerBuffer,
           _speaker_buf.get(),
           framesPerBuffer * sizeof(AudioDeviceFrameType));
    //构建一包回声消除数据包
    const int frames_before = std::min(
        _SampleRate - _DelayMs * _SampleRate / 1000, _SampleRate - _FrameSize);
    AEC_Item _tmp_aec_item(framesPerBuffer);
    if (in && _input_channels == 1) {
        memcpy(_tmp_aec_item.micro.data(), in,
               framesPerBuffer * sizeof(AudioDeviceFrameType));
    } else if (in && _input_channels > 1) {
        for (size_t frame = 0; frame < framesPerBuffer; ++frame) {
            int64_t sum = 0;
            for (int channel = 0; channel < _input_channels; ++channel) {
                sum += in[frame * _input_channels + channel];
            }
            _tmp_aec_item.micro[frame] =
                static_cast<AudioDeviceFrameType>(sum / _input_channels);
        }
    } else {
        std::fill(_tmp_aec_item.micro.begin(), _tmp_aec_item.micro.end(), 0);
    }
    memcpy(_tmp_aec_item.ref.data(), _speaker_ref_buf.get() + frames_before,
           framesPerBuffer * sizeof(AudioDeviceFrameType));
    enqueue_aec_item(std::move(_tmp_aec_item));
    return paContinue;
}

void AudioDevice::enqueue_aec_item(AEC_Item item)
{
    {
        std::lock_guard<std::mutex> lock(aec_queue_mtx_);
        if (aec_stop_) {
            return;
        }
        aec_queue_.push_back(std::move(item));
    }
    aec_queue_cv_.notify_one();
}

void AudioDevice::aec_worker_loop()
{
    for (;;) {
        AEC_Item item(0);
        {
            std::unique_lock<std::mutex> lock(aec_queue_mtx_);
            aec_queue_cv_.wait(lock, [this]() {
                return aec_stop_ || !aec_queue_.empty();
            });
            if (aec_stop_ && aec_queue_.empty()) {
                return;
            }
            item = std::move(aec_queue_.front());
            aec_queue_.pop_front();
        }
        aec_process(std::move(item));
    }
}

void AudioDevice::stop_aec_worker()
{
    {
        std::lock_guard<std::mutex> lock(aec_queue_mtx_);
        aec_stop_ = true;
    }
    aec_queue_cv_.notify_one();
    if (aec_worker_.joinable()) {
        aec_worker_.join();
    }
}

void AudioDevice::aec_process(AEC_Item item)
{
    // 执行 WebRTC AEC3 算法处理 item->micro 和 item->ref
    if (_aec_enable && aec3_config) {
        webrtc_aec3_cancel_echo(aec3_config, item.micro.data(),
                                item.ref.data());
    }
    if (_aec_micro_cb != nullptr) {
        int vad = 0;
        if (_vad) {
            vad = WebRtcVad_Process(
                reinterpret_cast<webrtc::VadInst *>(_vad), _SampleRate,
                reinterpret_cast<int16_t *>(item.micro.data()), _FrameSize);
        }
        if (vad < 0) {
            LOG(ERROR) << "人声检测错误";
        }
        bool is_speech = 1 == vad;
        if (_wake_word_config.enabled && _wake_word_config.debug &&
            (!_wake_have_vad_state || _wake_last_is_speech != is_speech)) {
            auto level = compute_audio_level(item.micro);
            std::ostringstream oss;
            oss << "[音频调试] WebRTC VAD: "
                << (is_speech ? "语音开始/持续" : "语音结束/静音")
                << " peak=" << level.peak
                << " avg_abs=" << level.avg_abs;
            emit_status(oss.str());
            _wake_have_vad_state = true;
            _wake_last_is_speech = is_speech;
        }
        if (!wake_word_gate(is_speech, item.micro))
            return;
        _aec_micro_cb(is_speech, item.micro.data(), _FrameSize);
    }
}

bool AudioDevice::wake_word_gate(bool isSpeech,
                                 std::vector<AudioDeviceFrameType> &micro)
{
    if (!_wake_word_config.enabled || !_wake_word_config.gate_callback ||
        !_wake_word_detector || !_wake_word_detector->enabled()) {
        return true;
    }

    if (_wake_active) {
        ++_wake_uploaded_frames;

        size_t current_generation =
            _speaker_write_generation.load(std::memory_order_relaxed);
        if (current_generation != _wake_seen_speaker_write_generation) {
            _wake_seen_speaker_write_generation = current_generation;
            _wake_no_speaker_write_frames = 0;
        } else {
            ++_wake_no_speaker_write_frames;
        }

        size_t speaker_readable =
            _speaker_buffered_frames.load(std::memory_order_relaxed);
        if (_wake_word_config.debug && _wake_uploaded_frames % 50 == 0) {
            auto level = compute_audio_level(micro);
            std::ostringstream oss;
            oss << "[唤醒词调试] 已唤醒上传中: uploaded_frames="
                << _wake_uploaded_frames
                << " vad=" << (isSpeech ? "speech" : "silence")
                << " speaker_readable=" << speaker_readable
                << " no_write_frames=" << _wake_no_speaker_write_frames
                << " peak=" << level.peak
                << " avg_abs=" << level.avg_abs;
            emit_status(oss.str());
        }

        if (speaker_readable == 0 && _wake_no_speaker_write_frames >=
                                         _wake_speaker_idle_timeout_frames) {
            reset_wake_gate();
            return false;
        }

        return true;
    }

    _wake_preroll.push_back(WakePrerollFrame{ isSpeech, micro });
    while (static_cast<int>(_wake_preroll.size()) > _wake_preroll_max_frames)
        _wake_preroll.pop_front();

    ++_wake_debug_frame_count;
    ++_wake_debug_kws_frames;
    if (_wake_word_config.debug && _wake_debug_frame_count % 50 == 0) {
        auto level = compute_audio_level(micro);
        std::ostringstream oss;
        oss << "[唤醒词调试] 等待唤醒: kws_frames="
            << _wake_debug_kws_frames
            << " vad=" << (isSpeech ? "speech" : "silence")
            << " peak=" << level.peak
            << " avg_abs=" << level.avg_abs
            << " preroll=" << _wake_preroll.size();
        emit_status(oss.str());
    }

    if (_wake_word_detector->accept(micro.data(), micro.size())) {
        std::string keyword = _wake_word_detector->last_keyword();
        _wake_active = true;
        _wake_no_speaker_write_frames = 0;
        _wake_seen_speaker_write_generation =
            _speaker_write_generation.load(std::memory_order_relaxed);
        _wake_uploaded_frames = 0;
        emit_status("检测到唤醒词: " + keyword);
        if (_wake_word_detected_cb)
            _wake_word_detected_cb(keyword);
        if (_wake_word_config.flush_wake_preroll) {
            flush_wake_preroll();
        }
    }

    return false;
}

void AudioDevice::flush_wake_preroll()
{
    if (!_aec_micro_cb)
        return;
    if (_wake_word_config.debug) {
        std::ostringstream oss;
        oss << "[唤醒词调试] 补发唤醒前音频: frames="
            << _wake_preroll.size();
        emit_status(oss.str());
    }
    for (auto &frame : _wake_preroll) {
        if (!frame.samples.empty())
            _aec_micro_cb(frame.is_speech, frame.samples.data(),
                          frame.samples.size());
    }
    _wake_preroll.clear();
}

void AudioDevice::reset_wake_gate()
{
    _wake_active = false;
    _wake_no_speaker_write_frames = 0;
    _wake_seen_speaker_write_generation =
        _speaker_write_generation.load(std::memory_order_relaxed);
    _wake_uploaded_frames = 0;
    _wake_preroll.clear();
    if (_wake_word_detector)
        _wake_word_detector->reset();
    emit_status("唤醒会话结束，重新等待唤醒词");
}

void AudioDevice::emit_status(std::string status) const
{
    if (_status_cb) {
        _status_cb(status);
    }
}
void AudioDevice::write(AudioDeviceFrameType *data, size_t size)
{
    if (!data || size == 0)
        return;
    {
        std::lock_guard<std::mutex> lock(speaker_rb_mtx_);
        _speaker_rb.write(data, size);
        // 在释放 ring buffer 锁之前更新水位，避免回调已读走数据后
        // 写线程才增加计数，造成“幽灵积压”并永久阻塞播放队列。
        _speaker_buffered_frames.fetch_add(size, std::memory_order_relaxed);
    }
    _speaker_write_generation.fetch_add(1, std::memory_order_relaxed);
    if (!speaker_write_logged_.exchange(true)) {
        int peak = 0;
        uint64_t abs_sum = 0;
        for (size_t i = 0; i < size; ++i) {
            const int magnitude = std::abs(static_cast<int>(data[i]));
            peak = std::max(peak, magnitude);
            abs_sum += static_cast<uint64_t>(magnitude);
        }
        LOG(INFO) << "首次写入扬声器 PCM: samples=" << size
                  << ", peak=" << peak
                  << ", avg_abs=" << (abs_sum / size);
    }
}
void AudioDevice::waitPlayingConsumption()
{
    {
        std::unique_lock<std::mutex> lock(play_cv_mtx_);
        play_cv_.wait(lock, [this] {
            return _speaker_buffered_frames.load(std::memory_order_relaxed) <=
                   2 * _FrameSize;
        });
    }
}
}
