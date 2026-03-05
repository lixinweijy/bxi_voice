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
 * @FilePath: /awsome_doubao2/include/AudioDevice.h
 * @Description:
 * @
 * @Copyright (c) 2026 by konodoki, All Rights Reserved.
 */
#pragma once
#include "portaudio.h"
#include "ringbuffer.hpp"
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <vector>
#include <boost/lockfree/spsc_queue.hpp>
#include <boost/thread/once.hpp>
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
            Pa_Initialize();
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
using SpeakerRingbuffer = jnk0le::Ringbuffer<AudioDeviceFrameType, 8192>;
using AecMicroCb = std::function<void(
    bool isSpeech, AudioDeviceFrameType *micro, size_t frameSize)>;
class AudioDevice {
private:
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
    SpeakerRingbuffer _speaker_rb;
    std::shared_ptr<AudioDeviceFrameType[]>
        _speaker_buf; //临时存储从ringbuf中取出的数据
    std::shared_ptr<AudioDeviceFrameType[]>
        _speaker_ref_buf; //这个缓冲区用于存储一秒内播放的所有声音，供回声消除参考
    boost::lockfree::spsc_queue<AEC_Item *, boost::lockfree::capacity<128>>
        _aec_free_queue;
    boost::lockfree::spsc_queue<AEC_Item *, boost::lockfree::capacity<128>>
        _aec_data_queue;
    // aec处理过后的音频流
    bool _aec_enable;
    std::shared_ptr<AudioDeviceFrameType[]> _aec_buf; //临时存储aec消除后的数据
    void *aec3_config;
    bool _aec_thread_shouldstop, _aec_thread_stoped;
    AecMicroCb _aec_micro_cb;
    void *_vad;
    void aec_process();

public:
    //使用此类前确保使用了Pa_Initialize
    AudioDevice(int SampleRate = 16000, int FrameSize = 1024, int DelayMs = 200,
                bool AecEnable = true, AecMicroCb aec_cb = nullptr);
    ~AudioDevice();
    void write(AudioDeviceFrameType *data, size_t size);
    void waitPlayingConsumption();
};
}