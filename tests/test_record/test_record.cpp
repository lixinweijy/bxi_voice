/*** 
 * @Author: konodoki 1326898804@qq.com
 * @Date: 2026-03-02 13:04:22
 * @LastEditors: konodoki 1326898804@qq.com
 * @LastEditTime: 2026-03-07 17:58:52
 * @FilePath: /awsome_doubao2/tests/test_record/test_record.cpp
 * @Description: 
 * @
 * @Copyright (c) 2026 by konodoki, All Rights Reserved. 
 */
#include "iostream"
#include "portaudio.h"
#include <chrono>
#include "test_ringbuffer.hpp"
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <math.h>
#include <omp.h>
#include "chrono"
#include "sndfile.h"
#include "webrtc_aec3.h"
#define SAMPLE_RATE 16000
#define FRAME_SIZE 1024
#define DELAY_MS 150
jnk0le::Ringbuffer<int16_t,FRAME_SIZE*4> play_rb;
typedef struct{
    int16_t micro[FRAME_SIZE];
    int16_t ref[FRAME_SIZE];
}AEC_Item;
jnk0le::Ringbuffer<AEC_Item,256> aec_rb;
int16_t ref_buff[SAMPLE_RATE]={0};//这个缓冲区用于存储一秒内播放的所有声音，供回声消除参考
int16_t play_buf[FRAME_SIZE]; 
//首先维护一个缓冲区，用于存储一个个麦克风帧，其中包含了对应回音消除的参考信号
//开一个线程，缓冲区里取出麦克风帧做回声消除后供用户读取。
int audio_cb(const void *inputBuffer, void *outputBuffer,
             unsigned long framesPerBuffer,
             const PaStreamCallbackTimeInfo *timeInfo,
             PaStreamCallbackFlags statusFlags, void *userData)
{
    /* Cast data passed through stream to our structure. */
    int16_t *in = (int16_t *)inputBuffer;
    int16_t *out = (int16_t *)outputBuffer;
    //播放
    play_rb.readBuff(play_buf,FRAME_SIZE);
    memcpy(out, play_buf, sizeof(int16_t) * FRAME_SIZE);
    //更新一秒内播放音频的缓冲区
    memcpy(ref_buff, ref_buff+FRAME_SIZE, (SAMPLE_RATE - FRAME_SIZE)*sizeof(int16_t));
    memcpy(ref_buff+SAMPLE_RATE-FRAME_SIZE, out, FRAME_SIZE*sizeof(int16_t));
    //根据延迟估计出那段音频
    int frames_before =SAMPLE_RATE - DELAY_MS * SAMPLE_RATE / 1000;
    frames_before=std::min(frames_before,SAMPLE_RATE-FRAME_SIZE);
    AEC_Item item;
    memcpy(item.micro, in, FRAME_SIZE*sizeof(int16_t));
    memcpy(item.ref, ref_buff+frames_before, FRAME_SIZE*sizeof(int16_t));
    aec_rb.insert(&item);
    return paContinue;
}
int main(int argc, char **argv)
{
    Pa_Initialize();
    printf("Hello TestRecord! PortAudio Ver:%s\r\n", Pa_GetVersionText());
    //打开输入wav文件
    SNDFILE *inout_sndfile,*output_sndfile;
    SF_INFO sfinfo;
    sfinfo.samplerate = SAMPLE_RATE;
    sfinfo.channels = 1;
    sfinfo.format = SF_FORMAT_WAV | SF_FORMAT_PCM_16;
    sfinfo.frames = 0;
    inout_sndfile = sf_open("output1.wav", SFM_READ, &sfinfo);
    if (!inout_sndfile) {
        std::cout << "无法打开wav文件" << std::endl;
        return 1;
    }
    //打开输出wav文件
    sfinfo.samplerate = 16000;
    sfinfo.channels = 1;
    sfinfo.format = SF_FORMAT_WAV | SF_FORMAT_PCM_16;
    sfinfo.frames = 0;
    output_sndfile = sf_open("result.wav", SFM_WRITE, &sfinfo);
    if (!output_sndfile) {
        std::cout << "无法创建wav文件" << std::endl;
        return 1;
    }
    //输入输出流
    PaStream *stream;
    const int total_frames = 3 * SAMPLE_RATE;
    int err;
    err = Pa_OpenDefaultStream(&stream, 1, 1,
                               paInt16, SAMPLE_RATE, FRAME_SIZE, audio_cb,
                               NULL);
    err = Pa_StartStream(stream);
    int16_t buf[FRAME_SIZE];
    while (true) {
        while (play_rb.readAvailable() > 2* FRAME_SIZE) {}
        size_t read_size = sf_read_short(inout_sndfile, buf, FRAME_SIZE);
        play_rb.writeBuff(buf,read_size);
        if(read_size < FRAME_SIZE) break;
    }
    printf("队列长度：%lu，处理中\r\n",aec_rb.readAvailable());
    //创建aec
    int echo_option = WEBRTC_AEC_OPTION_USE_NOISE_SUPPRESSOR |
                      WEBRTC_AEC_OPTION_USE_GAIN_CONTROLLER;
    void *aec3_config;
    int ret = webrtc_aec3_create(&aec3_config, SAMPLE_RATE, 1, FRAME_SIZE, 512,
                                 echo_option);
    if (ret != WEBRTC_AEC_ERROR_SUCCESS) {
        std::cerr << "webrtc_aec3_create error!" << ret << std::endl;
    }
    while (aec_rb.readAvailable()>0) {
        AEC_Item item;
        aec_rb.readBuff(&item,1);
        webrtc_aec3_cancel_echo(aec3_config,item.micro,item.ref);
        sf_write_short(output_sndfile, item.micro, FRAME_SIZE);
    }
error:
    Pa_Terminate();
    fprintf(stderr, "An error occurred while using the portaudio stream\n");
    fprintf(stderr, "Error number: %d\n", err);
    fprintf(stderr, "Error message: %s\n", Pa_GetErrorText(err));
    sf_close(inout_sndfile);
    return 0;
}