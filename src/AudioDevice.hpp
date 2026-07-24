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
    PortAudioGuard();
    ~PortAudioGuard();

private:
    static int count_;
    static std::mutex mutex_;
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
using AudioDeviceStatusCb = std::function<void(std::string const &status)>;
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
    int _input_channels{ 1 };
    int _output_channels{ 1 };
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
    // MagicRingBuffer 本身不保证线程安全：播放线程写，PortAudio 回调线程读。
    std::mutex speaker_rb_mtx_;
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
    AudioDeviceStatusCb _status_cb;
    void *_vad;
    WakeWordConfig _wake_word_config;
    AudioDeviceConfig _audio_device_config;
    std::unique_ptr<WakeWordDetector> _wake_word_detector;
    std::deque<WakePrerollFrame> _wake_preroll;
    std::atomic<size_t> _speaker_buffered_frames{ 0 };
    std::atomic<size_t> _speaker_write_generation{ 0 };
    std::atomic_bool speaker_write_logged_{ false };
    std::atomic_bool speaker_callback_logged_{ false };
    std::atomic_bool missing_input_logged_{ false };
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
    void emit_status(std::string status) const;
    void flush_wake_preroll();
    void reset_wake_gate();

public:
    //使用此类前确保使用了Pa_Initialize
    AudioDevice(int SampleRate = 16000, int FrameSize = 320, int DelayMs = 200,
                bool AecEnable = true, AecMicroCb aec_cb = nullptr,
                WakeWordConfig wake_word_config = {},
                WakeWordDetectedCb wake_word_detected_cb = nullptr,
                AudioDeviceConfig audio_device_config = {},
                AudioDeviceStatusCb status_cb = nullptr);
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
