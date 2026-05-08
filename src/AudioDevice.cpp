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
#include "AudioDevice.hpp"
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
#include <utility>
namespace konodoki
{
AudioDevice::AudioDevice(int SampleRate, int FrameSize, int DelayMs,
                         bool AecEnable, AecMicroCb aec_cb)
    : _SampleRate(SampleRate)
    , _FrameSize(FrameSize)
    , _DelayMs(DelayMs)
    , _aec_enable(AecEnable)
    , _aec_micro_cb(aec_cb)
    , _speaker_rb(10)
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
}
AudioDevice::~AudioDevice()
{
    Pa_StopStream(stream);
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
    if (_speaker_rb.readable() > framesPerBuffer) {
        _speaker_rb.read( _speaker_buf.get(),framesPerBuffer);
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
    static const int frames_before = std::min(
        _SampleRate - _DelayMs * _SampleRate / 1000, _SampleRate - _FrameSize);
    AEC_Item _tmp_aec_item(framesPerBuffer);
    memcpy(_tmp_aec_item.micro.data(), in,
           framesPerBuffer * sizeof(AudioDeviceFrameType));
    memcpy(_tmp_aec_item.ref.data(), _speaker_ref_buf.get() + frames_before,
           framesPerBuffer * sizeof(AudioDeviceFrameType));
    boost::asio::post(strand_, [this,_tmp_aec_item]() mutable {
        aec_process(std::move(_tmp_aec_item));
    });
    return paContinue;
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
            reinterpret_cast<webrtc::VadInst *>(_vad), 16000,
            reinterpret_cast<int16_t *>(item.micro.data()), _FrameSize);
        if (vad < 0) {
            printf("人声检测错误!\r\n");
        }
        _aec_micro_cb(1 == vad, item.micro.data(), _FrameSize);
    }
}
void AudioDevice::write(AudioDeviceFrameType *data, size_t size)
{
    _speaker_rb.write(data,size);
}
void AudioDevice::waitPlayingConsumption()
{
    {
        std::unique_lock<std::mutex> lock(play_cv_mtx_);
        play_cv_.wait(lock, [this] {
            return _speaker_rb.readable() <= 2 * _FrameSize;
        });
    }
}
}