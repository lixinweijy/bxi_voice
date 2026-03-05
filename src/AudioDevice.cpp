/***
 * @Author: konodoki 1326898804@qq.com
 * @Date: 2026-03-02 13:16:44
 * @LastEditors: konodoki 1326898804@qq.com
 * @LastEditTime: 2026-03-02 17:57:18
 * @FilePath: /awsome_doubao2/src/AudioDevice.cpp
 * @Description:
 * @
 * @Copyright (c) 2026 by konodoki, All Rights Reserved.
 */
#include "AudioDevice.h"
#include "portaudio.h"
#include "webrtc/vad/webrtc_vad.hpp"
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <functional>
#include <thread>
#include "webrtc_aec3.h"
#include "webrtc/webrtc.hpp"
namespace konodoki
{
AudioDevice::AudioDevice(int SampleRate, int FrameSize, int DelayMs,
                         bool AecEnable, AecMicroCb aec_cb)
    : _SampleRate(SampleRate)
    , _FrameSize(FrameSize)
    , _DelayMs(DelayMs)
    , _aec_enable(AecEnable)
    , _aec_micro_cb(aec_cb)
    , audio_guard_()
{
    //获取默认麦克风
    if (_DelayMs == -1) {
        const PaDeviceInfo *micro =
            Pa_GetDeviceInfo(Pa_GetDefaultInputDevice());
        const PaDeviceInfo *speaker =
            Pa_GetDeviceInfo(Pa_GetDefaultOutputDevice());
        printf("估计环路总延迟为: %f ~ %f\r\n",
               micro->defaultLowInputLatency + speaker->defaultLowOutputLatency,
               micro->defaultHighInputLatency +
                   speaker->defaultHighOutputLatency);
        _DelayMs =
            (micro->defaultLowInputLatency + speaker->defaultLowOutputLatency +
             micro->defaultHighInputLatency +
             speaker->defaultHighOutputLatency) *
            1000 / 2;
    }
    //创建音频流
    PaStream *stream;
    int err;
    err = Pa_OpenDefaultStream(&stream, 1, 1, paInt16, SampleRate, FrameSize,
                               &AudioDevice::paCallback, this);
    err = Pa_StartStream(stream);
    if (err != paNoError) {
        fprintf(stderr, "Error! %s", Pa_GetErrorText(err));
    }
    _speaker_buf = std::shared_ptr<AudioDeviceFrameType[]>(
        new AudioDeviceFrameType[FrameSize]);
    _speaker_ref_buf = std::shared_ptr<AudioDeviceFrameType[]>(
        new AudioDeviceFrameType[SampleRate]);
    _aec_buf = std::shared_ptr<AudioDeviceFrameType[]>(
        new AudioDeviceFrameType[FrameSize]);
    for (int i = 0; i < 128; ++i) {
        _aec_free_queue.push(new AEC_Item(FrameSize));
    }
    //创建aec
    int echo_option = WEBRTC_AEC_OPTION_USE_NOISE_SUPPRESSOR |
                      WEBRTC_AEC_OPTION_USE_GAIN_CONTROLLER;
    int ret = webrtc_aec3_create(&aec3_config, SampleRate, 1, FrameSize, 512,
                                 echo_option);
    if (ret != WEBRTC_AEC_ERROR_SUCCESS) {
        fprintf(stderr, "webrtc_aec3_create error!");
    }
    //人声检测
    _vad = webrtc::WebRtcVad_Create();
    if (_vad == nullptr) {
        printf("create vad failed\r\n");
    }
    if (WebRtcVad_Init(reinterpret_cast<webrtc::VadInst *>(_vad)) == -1) {
        printf("vad init failed\r\n");
    }
    WebRtcVad_set_mode(reinterpret_cast<webrtc::VadInst *>(_vad), 3);
    //启动aec处理线程
    std::thread aec_thread(&AudioDevice::aec_process, this);
    aec_thread.detach();
}
AudioDevice::~AudioDevice()
{
    Pa_StopStream(stream);
    _aec_thread_shouldstop = true;
    while (!_aec_thread_stoped)
        ;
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
    if (_speaker_rb.readAvailable() > framesPerBuffer) {
        _speaker_rb.readBuff(_speaker_buf.get(), framesPerBuffer);
        memcpy(out, _speaker_buf.get(),
               framesPerBuffer * sizeof(AudioDeviceFrameType));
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
    int frames_before = std::min(_SampleRate - _DelayMs * _SampleRate / 1000,
                                 _SampleRate - _FrameSize);
    AEC_Item *_tmp_aec_item = nullptr;
    if (_aec_free_queue.pop(_tmp_aec_item)) { // 从空闲池拿一个指针，0 耗时
        memcpy(_tmp_aec_item->micro.data(), in,
               framesPerBuffer * sizeof(AudioDeviceFrameType));
        memcpy(_tmp_aec_item->ref.data(),
               _speaker_ref_buf.get() + frames_before,
               framesPerBuffer * sizeof(AudioDeviceFrameType));
        // std::copy(in, in + framesPerBuffer, _tmp_aec_item->micro.begin());
        // std::copy(_speaker_ref_buf.get(),
        // _speaker_ref_buf.get()+framesPerBuffer, _tmp_aec_item->ref.begin());
        _aec_data_queue.push(_tmp_aec_item); // 塞进数据队列
    } else {
        // 说明处理线程太慢，池子干了，发生丢帧
        printf("发生丢帧\r\n");
    }
    if (_aec_thread_shouldstop) {
        return paComplete;
    }
    return paContinue;
}
void AudioDevice::aec_process()
{
    _aec_thread_shouldstop = false;
    _aec_thread_stoped = false;
    while (true) {
        AEC_Item *item = nullptr;
        if (_aec_data_queue.pop(item)) {
            // 执行 WebRTC AEC3 算法处理 item->micro 和 item->ref
            memcpy(_aec_buf.get(), item->micro.data(),
                   sizeof(AudioDeviceFrameType) * _FrameSize);
            if (_aec_enable) {
                webrtc_aec3_cancel_echo(aec3_config, _aec_buf.get(),
                                        item->ref.data());
            }
            if (_aec_micro_cb != nullptr) {
                int vad = WebRtcVad_Process(
                    reinterpret_cast<webrtc::VadInst *>(_vad), 16000,
                    reinterpret_cast<int16_t *>(_aec_buf.get()), _FrameSize);
                if (vad < 0) {
                    printf("人声检测错误!\r\n");
                }
                _aec_micro_cb(1 == vad, _aec_buf.get(), _FrameSize);
            }
            // 处理完后，还回空闲池供回调复用
            _aec_free_queue.push(item);
        } else {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
    }
    _aec_thread_stoped = true;
}
void AudioDevice::write(AudioDeviceFrameType *data, size_t size)
{
    _speaker_rb.writeBuff(data, size);
}
void AudioDevice::waitPlayingConsumption()
{
    {
        std::unique_lock<std::mutex> lock(play_cv_mtx_);
        play_cv_.wait(lock, [this] {
            return _speaker_rb.readAvailable() <= 2*_FrameSize;
        });
    }
}
}