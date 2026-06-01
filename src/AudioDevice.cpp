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
#include <cstring>
#include <functional>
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
        PaError err = Pa_Initialize();
        if (err != paNoError) {
            throw std::runtime_error(std::string("PortAudio 初始化失败: ") +
                                     Pa_GetErrorText(err));
        }

        int num_devices = Pa_GetDeviceCount();
        if (num_devices < 0) {
            std::string message =
                std::string("获取设备数量错误: ") +
                Pa_GetErrorText(num_devices);
            Pa_Terminate();
            throw std::runtime_error(message);
        }

        if (num_devices == 0) {
            LOG(WARNING) << "未找到任何音频设备";
        }

        PaDeviceIndex default_input = Pa_GetDefaultInputDevice();
        if (default_input == paNoDevice) {
            LOG(WARNING) << "系统未找到可用的默认输入设备";
        }

        PaDeviceIndex default_output = Pa_GetDefaultOutputDevice();
        if (default_output == paNoDevice) {
            LOG(WARNING) << "系统未找到可用的默认输出设备";
        }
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
            throw std::runtime_error(
                "wake_word requires encoder, decoder, joiner and tokens");
        }
        if (config_.keywords_file.empty() && config_.keywords.empty()) {
            throw std::runtime_error(
                "wake_word requires keywords_file or keywords");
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
        if (!spotter_)
            throw std::runtime_error(
                "failed to create sherpa-onnx keyword spotter");

        stream_ = SherpaOnnxCreateKeywordStream(spotter_);
        if (!stream_)
            throw std::runtime_error(
                "failed to create sherpa-onnx keyword stream");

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

    // 处理输入设备
    if (inputDeviceName != NULL && strlen(inputDeviceName) > 0) {
        memset(&inputParams, 0, sizeof(PaStreamParameters));
        PaDeviceIndex devIndex = findDeviceByName(inputDeviceName, -1);
        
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
                oss << "输入设备: [" << devIndex << "] "
                    << devInfo->name
                    << " (输入通道: " << inputParams.channelCount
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
        PaDeviceIndex devIndex = findDeviceByName(outputDeviceName, -1);
        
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
                oss << "输出设备: [" << devIndex << "] "
                    << devInfo->name
                    << " (输出通道: " << outputParams.channelCount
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

    // 如果任何一个设备需要使用默认设备，就用 Pa_OpenDefaultStream
    if (useDefaultInput || useDefaultOutput || !foundAnyDevice) {
        int inputChannels = 0;
        int outputChannels = 0;
        
        // 打印默认设备信息
        if (useDefaultInput) {
            PaDeviceIndex defaultInput = Pa_GetDefaultInputDevice();
            if (defaultInput != paNoDevice) {
                const PaDeviceInfo *defaultInputInfo = Pa_GetDeviceInfo(defaultInput);
                std::ostringstream oss;
                oss << "默认输入设备: [" << defaultInput << "] "
                    << defaultInputInfo->name
                    << " (最大输入通道: "
                    << defaultInputInfo->maxInputChannels << ")";
                emit_status(oss.str());
            } else {
                LOG(WARNING) << "没有可用的默认输入设备";
            }
        }
        
        if (useDefaultOutput) {
            PaDeviceIndex defaultOutput = Pa_GetDefaultOutputDevice();
            if (defaultOutput != paNoDevice) {
                const PaDeviceInfo *defaultOutputInfo = Pa_GetDeviceInfo(defaultOutput);
                std::ostringstream oss;
                oss << "默认输出设备: [" << defaultOutput << "] "
                    << defaultOutputInfo->name
                    << " (最大输出通道: "
                    << defaultOutputInfo->maxOutputChannels << ")";
                emit_status(oss.str());
            } else {
                LOG(WARNING) << "没有可用的默认输出设备";
            }
        }
        
        // 确定输入通道数
        if (!useDefaultInput && inputParamsPtr != NULL) {
            inputChannels = inputParamsPtr->channelCount;
        } else if (useDefaultInput && (inputDeviceName != NULL || foundAnyDevice)) {
            inputChannels = numChannels;
        } else if (!foundAnyDevice && inputDeviceName == NULL && outputDeviceName == NULL) {
            inputChannels = 1;
            outputChannels = 1;
        }
        
        // 确定输出通道数
        if (!useDefaultOutput && outputParamsPtr != NULL) {
            outputChannels = outputParamsPtr->channelCount;
        } else if (useDefaultOutput && (outputDeviceName != NULL || foundAnyDevice)) {
            outputChannels = numChannels;
        } else if (!foundAnyDevice && inputDeviceName == NULL && outputDeviceName == NULL) {
            inputChannels = 1;
            outputChannels = 1;
        }
        
        // 如果只需要输出或只需要输入
        if (inputDeviceName == NULL && inputParamsPtr == NULL) {
            inputChannels = 0;
        }
        if (outputDeviceName == NULL && outputParamsPtr == NULL) {
            outputChannels = 0;
        }
        
        {
            std::ostringstream oss;
            oss << "使用 Pa_OpenDefaultStream (输入通道: "
                << inputChannels << ", 输出通道: " << outputChannels
                << ", 采样率: " << sampleRate << ")";
            emit_status(oss.str());
        }
        
        err = Pa_OpenDefaultStream(stream, 
                                   inputChannels,
                                   outputChannels,
                                   paInt16,
                                   sampleRate,
                                   framesPerBuffer,
                                   cb,
                                   userdata);
    } else {
        // 两个设备都成功找到且都是指定的，使用 Pa_OpenStream
        emit_status("使用 Pa_OpenStream (指定设备)");
        err = Pa_OpenStream(stream, inputParamsPtr, outputParamsPtr,
                            sampleRate, framesPerBuffer, paNoFlag, cb, userdata);
    }

    if (err != paNoError) {
        LOG(ERROR) << "打开流失败: " << Pa_GetErrorText(err);
    } else {
        std::ostringstream oss;
        oss << "成功打开流 (采样率: " << sampleRate
            << " Hz, 缓冲: " << framesPerBuffer << " frames)";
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
        const PaDeviceInfo *micro =
            Pa_GetDeviceInfo(Pa_GetDefaultInputDevice());
        const PaDeviceInfo *speaker =
            Pa_GetDeviceInfo(Pa_GetDefaultOutputDevice());
        std::ostringstream oss;
        oss << "估计环路总延迟为: "
            << micro->defaultLowInputLatency +
                   speaker->defaultLowOutputLatency
            << " ~ "
            << micro->defaultHighInputLatency +
                   speaker->defaultHighOutputLatency;
        emit_status(oss.str());
        _DelayMs =
            (micro->defaultLowInputLatency + speaker->defaultLowOutputLatency +
             micro->defaultHighInputLatency +
             speaker->defaultHighOutputLatency) *
            1000 / 2;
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
        new AudioDeviceFrameType[_SampleRate]);
    //创建aec
    int echo_option = WEBRTC_AEC_OPTION_USE_NOISE_SUPPRESSOR |
                      WEBRTC_AEC_OPTION_USE_GAIN_CONTROLLER;
    int ret = webrtc_aec3_create(&aec3_config, _SampleRate, 1, _FrameSize, 512,
                                 echo_option);
    if (ret != WEBRTC_AEC_ERROR_SUCCESS) {
        LOG(ERROR) << "webrtc_aec3_create error";
    }
    //人声检测
    _vad = webrtc::WebRtcVad_Create();
    if (_vad == nullptr) {
        LOG(ERROR) << "create vad failed";
    }
    if (WebRtcVad_Init(reinterpret_cast<webrtc::VadInst *>(_vad)) == -1) {
        LOG(ERROR) << "vad init failed";
    }
    WebRtcVad_set_mode(reinterpret_cast<webrtc::VadInst *>(_vad), 3);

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
    //判断播放队列有没有东西
    size_t readable = _speaker_rb.readable();
    if (readable > 0) {
        size_t frames_to_read =
            std::min(static_cast<size_t>(framesPerBuffer), readable);
        _speaker_rb.read(_speaker_buf.get(), frames_to_read);
        subtract_saturating(_speaker_buffered_frames, frames_to_read);
        memcpy(out, _speaker_buf.get(),
               frames_to_read * sizeof(AudioDeviceFrameType));
        if (frames_to_read < framesPerBuffer) {
            memset(out + frames_to_read, 0,
                   (framesPerBuffer - frames_to_read) *
                       sizeof(AudioDeviceFrameType));
        }
        // 消费后通知，让写入线程检查水位
        play_cv_.notify_one();
    } else {
        memset(out, 0, sizeof(AudioDeviceFrameType) * framesPerBuffer);
        // 缓冲区空了也通知，让写入线程可以继续填充
        play_cv_.notify_one();
    }
    //存储1秒内的所有播放过的声音，用于回声消除
    memcpy(_speaker_ref_buf.get(), _speaker_ref_buf.get() + framesPerBuffer,
           (_SampleRate - framesPerBuffer) * sizeof(AudioDeviceFrameType));
    memcpy(_speaker_ref_buf.get() + _SampleRate - framesPerBuffer, out,
           framesPerBuffer * sizeof(AudioDeviceFrameType));
    //构建一包回声消除数据包
    const int frames_before = std::min(
        _SampleRate - _DelayMs * _SampleRate / 1000, _SampleRate - _FrameSize);
    AEC_Item _tmp_aec_item(framesPerBuffer);
    memcpy(_tmp_aec_item.micro.data(), in,
           framesPerBuffer * sizeof(AudioDeviceFrameType));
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
    if (_aec_enable) {
        webrtc_aec3_cancel_echo(aec3_config, item.micro.data(),
                                item.ref.data());
    }
    if (_aec_micro_cb != nullptr) {
        int vad = WebRtcVad_Process(
            reinterpret_cast<webrtc::VadInst *>(_vad), _SampleRate,
            reinterpret_cast<int16_t *>(item.micro.data()), _FrameSize);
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
    _speaker_rb.write(data, size);
    _speaker_buffered_frames.fetch_add(size, std::memory_order_relaxed);
    _speaker_write_generation.fetch_add(1, std::memory_order_relaxed);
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
