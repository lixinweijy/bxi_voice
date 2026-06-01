/***
 * @                       _oo0oo_
 * @                      o8888888o
 * @                      88" . "88
 * @                      (| -_- |)
 * @                      0\  =  /0
 * @                    ___/`---'\___
 * @                  .' \\|     |// '.
 * @                 / \\|||  :  |||// \
 * @                / _||||| -:- |||||- \
 * @               |   | \\\  - /// |   |
 * @               | \_|  ''\---/''  |_/ |
 * @               \  .-\__  '-'  ___/-. /
 * @             ___'. .'  /--.--\  `. .'___
 * @          ."" '<  `.___\_<|>_/___.' >' "".
 * @         | | :  `- \`.;`\ _ /`;.`/ - ` : | |
 * @         \  \ `_.   \_ __\ /__ _/   .-` /  /
 * @     =====`-.____`.___ \_____/___.-`___.-'=====
 * @                       `=---='
 * @
 * @
 * @     ~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~
 * @
 * @           佛祖保佑     永不宕机     永无BUG
 */

/***
 * @Author: konodoki 1326898804@qq.com
 * @Date: 2026-03-02 17:48:14
 * @LastEditors: konodoki 1326898804@qq.com
 * @LastEditTime: 2026-03-02 17:48:19
 * @FilePath: /bxi-voice/include/AudioDevice.h
 * @Description:
 * @
 * @Copyright (c) 2026 by konodoki, All Rights Reserved.
 */
#pragma once
#include "portaudio.h"
#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <functional>
#include <memory>
#include <mutex>
#include <deque>
#include <thread>
#include <string>
#include <vector>
#include "mrbuffer.hpp"

namespace konodoki
{
/* -------------------------------------------------------------------------- */
/*                              用于自动初始化PortAudio */
/* -------------------------------------------------------------------------- */
class PortAudioGuard {
public:
    PortAudioGuard()
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (count_ == 0) {
            PaError err = Pa_Initialize();
            if (err != paNoError) {
                fprintf(stderr, "PortAudio 初始化失败: %s\n",
                        Pa_GetErrorText(err));
                exit(-1);
            }
            int numDevices = Pa_GetDeviceCount();
            if (numDevices < 0) {
                fprintf(stderr, "获取设备数量错误: %s\n",
                        Pa_GetErrorText(numDevices));
                Pa_Terminate();
                exit(-1);
            }

            if (numDevices == 0) {
                printf("未找到任何音频设备。\n");
            } else {
                printf("找到 %d 个音频设备:\n\n", numDevices);
            }

            // 2. 循环遍历所有设备，获取并打印其信息
            // for (int i = 0; i < numDevices; ++i) {
            //     const PaDeviceInfo *deviceInfo = Pa_GetDeviceInfo(i);
            //     if (deviceInfo == NULL) {
            //         continue; // 跳过无效的设备信息
            //     }

            //     // 根据最大输入/输出通道数来判断设备类型
            //     const char *type = "未知";
            //     if (deviceInfo->maxInputChannels > 0 &&
            //         deviceInfo->maxOutputChannels > 0) {
            //         type = "麦克风 + 扬声器 (全双工)";
            //     } else if (deviceInfo->maxInputChannels > 0) {
            //         type = "麦克风 (仅输入)";
            //     } else if (deviceInfo->maxOutputChannels > 0) {
            //         type = "扬声器/耳机 (仅输出)";
            //     }

            //     // 打印设备的详细信息
            //     printf("设备 #%d: [%s]\n", i, type);
            //     printf("  名称: %s\n", deviceInfo->name);
            //     printf("  最大输入通道数: %d\n", deviceInfo->maxInputChannels);
            //     printf("  最大输出通道数: %d\n", deviceInfo->maxOutputChannels);
            //     printf("  默认采样率: %.0f Hz\n\n",
            //            deviceInfo->defaultSampleRate);
            // }

            // 1. 获取默认输入设备（麦克风）的ID
            PaDeviceIndex defaultInputDeviceId = Pa_GetDefaultInputDevice();
            // 2. 获取默认输出设备（扬声器）的ID
            PaDeviceIndex defaultOutputDeviceId = Pa_GetDefaultOutputDevice();

            // 3. 根据ID获取并打印详细信息
            printf("=== 默认麦克风 (输入设备) ===\n");
            if (defaultInputDeviceId == paNoDevice) {
                printf("错误：系统未找到可用的默认输入设备。\n");
            } else {
                const PaDeviceInfo *inputDeviceInfo =
                    Pa_GetDeviceInfo(defaultInputDeviceId);
                printf("设备 ID: %d\n", defaultInputDeviceId);
                printf("设备名称: %s\n", inputDeviceInfo->name);
                printf("最大输入通道数: %d\n",
                       inputDeviceInfo->maxInputChannels);
                printf("默认采样率: %.0f Hz\n",
                       inputDeviceInfo->defaultSampleRate);
                // 对于输入设备，我们关心的是默认的低延迟输入延迟
                printf("默认低输入延迟: %.3f 秒\n",
                       inputDeviceInfo->defaultLowInputLatency);
            }

            printf("\n=== 默认扬声器 (输出设备) ===\n");
            if (defaultOutputDeviceId == paNoDevice) {
                printf("错误：系统未找到可用的默认输出设备。\n");
            } else {
                const PaDeviceInfo *outputDeviceInfo =
                    Pa_GetDeviceInfo(defaultOutputDeviceId);
                printf("设备 ID: %d\n", defaultOutputDeviceId);
                printf("设备名称: %s\n", outputDeviceInfo->name);
                printf("最大输出通道数: %d\n",
                       outputDeviceInfo->maxOutputChannels);
                printf("默认采样率: %.0f Hz\n",
                       outputDeviceInfo->defaultSampleRate);
                // 对于输出设备，我们关心的是默认的低延迟输出延迟
                printf("默认低输出延迟: %.3f 秒\n",
                       outputDeviceInfo->defaultLowOutputLatency);
            }
        }
        ++count_;
    }

    ~PortAudioGuard()
    {
        std::lock_guard<std::mutex> lock(mutex_);
        --count_;
        if (count_ == 0) {
            Pa_Terminate();
        }
    }

private:
    static inline int count_ = 0;
    static inline std::mutex mutex_;
};
using AudioDeviceFrameType = int16_t;
struct WakeWordConfig {
    bool enabled{ false };
    bool flush_wake_preroll{ false };
    bool gate_callback{ true };
    std::string engine{ "sherpa_onnx" };
    std::string encoder;
    std::string decoder;
    std::string joiner;
    std::string tokens;
    std::string keywords_file;
    std::string keywords;
    std::string onnx_provider{ "cpu" };
    std::string model_type;
    int sample_rate{ 16000 };
    int feature_dim{ 80 };
    int num_threads{ 1 };
    int max_active_paths{ 4 };
    int num_trailing_blanks{ 1 };
    int preroll_ms{ 600 };
    int speaker_idle_timeout_ms{ 10000 };
    float keywords_score{ 1.0f };
    float keywords_threshold{ 0.25f };
    bool debug{ false };
};

struct AudioDeviceConfig {
    std::string input_device_name{ "pulse" };
    std::string output_device_name{ "pulse" };
};

struct AEC_Item {
    std::vector<AudioDeviceFrameType> micro;
    std::vector<AudioDeviceFrameType> ref;
    // 初始化构造函数
    AEC_Item(size_t frameSize)
        : micro(frameSize)
        , ref(frameSize)
    {
    }
};
using AecMicroCb = std::function<void(
    bool isSpeech, AudioDeviceFrameType *micro, size_t frameSize)>;
using WakeWordDetectedCb = std::function<void(std::string keyword)>;
class WakeWordDetector;
class AudioDevice {
private:
    struct WakePrerollFrame {
        bool is_speech{};
        std::vector<AudioDeviceFrameType> samples;
    };

    //用于自动初始化portaudio
    PortAudioGuard audio_guard_;
    const int _SampleRate;
    const int _FrameSize;
    int _DelayMs;
    PaStream *stream;
    static int paCallback(const void *inputBuffer, void *outputBuffer,
                          unsigned long framesPerBuffer,
                          const PaStreamCallbackTimeInfo *timeInfo,
                          PaStreamCallbackFlags statusFlags, void *userData);
    int audio_cb(const void *inputBuffer, void *outputBuffer,
                 unsigned long framesPerBuffer,
                 const PaStreamCallbackTimeInfo *timeInfo,
                 PaStreamCallbackFlags statusFlags);
    //播放环形缓冲区
    std::mutex play_cv_mtx_;
    std::condition_variable play_cv_;
    MagicRingBuffer<AudioDeviceFrameType> _speaker_rb;
    std::shared_ptr<AudioDeviceFrameType[]>
        _speaker_buf; //临时存储从ringbuf中取出的数据
    std::shared_ptr<AudioDeviceFrameType[]>
        _speaker_ref_buf; //这个缓冲区用于存储一秒内播放的所有声音，供回声消除参考
    //回声消除后台队列。单线程消费，保持原 strand 串行处理语义。
    std::thread aec_worker_;
    std::mutex aec_queue_mtx_;
    std::condition_variable aec_queue_cv_;
    std::deque<AEC_Item> aec_queue_;
    bool aec_stop_{ false };
    // aec处理过后的音频流
    bool _aec_enable;
    void *aec3_config;
    AecMicroCb _aec_micro_cb;
    WakeWordDetectedCb _wake_word_detected_cb;
    void *_vad;
    WakeWordConfig _wake_word_config;
    AudioDeviceConfig _audio_device_config;
    std::unique_ptr<WakeWordDetector> _wake_word_detector;
    std::deque<WakePrerollFrame> _wake_preroll;
    std::atomic<size_t> _speaker_buffered_frames{ 0 };
    std::atomic<size_t> _speaker_write_generation{ 0 };
    bool _wake_active{ false };
    int _wake_preroll_max_frames{ 0 };
    int _wake_speaker_idle_timeout_frames{ 0 };
    int _wake_no_speaker_write_frames{ 0 };
    size_t _wake_seen_speaker_write_generation{ 0 };
    bool _wake_have_vad_state{ false };
    bool _wake_last_is_speech{ false };
    size_t _wake_debug_frame_count{ 0 };
    size_t _wake_debug_kws_frames{ 0 };
    size_t _wake_uploaded_frames{ 0 };
    void enqueue_aec_item(AEC_Item item);
    void aec_worker_loop();
    void stop_aec_worker();
    void aec_process(AEC_Item item);
    bool wake_word_gate(bool isSpeech,
                        std::vector<AudioDeviceFrameType> &micro);
    void flush_wake_preroll();
    void reset_wake_gate();

public:
    //使用此类前确保使用了Pa_Initialize
    AudioDevice(int SampleRate = 16000, int FrameSize = 320, int DelayMs = 200,
                bool AecEnable = true, AecMicroCb aec_cb = nullptr,
                WakeWordConfig wake_word_config = {},
                WakeWordDetectedCb wake_word_detected_cb = nullptr,
                AudioDeviceConfig audio_device_config = {});
    ~AudioDevice();
    PaDeviceIndex findDeviceByName(const char *targetDeviceName,
                                   PaHostApiIndex preferredHostApi);
    PaError openStreamByName(const char *inputDeviceName,
                             const char *outputDeviceName, PaStream **stream,
                             int sampleRate, int framesPerBuffer,
                             int numChannels, PaStreamCallback cb,
                             void *userdata);
    void write(AudioDeviceFrameType *data, size_t size);
    void waitPlayingConsumption();
};
}
