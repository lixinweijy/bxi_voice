/*** 
 * @Author: konodoki 1326898804@qq.com
 * @Date: 2026-03-02 19:03:31
 * @LastEditors: konodoki 1326898804@qq.com
 * @LastEditTime: 2026-03-04 14:42:36
 * @FilePath: /awsome_doubao2/tests/test_aec/test_aec.cpp
 * @Description: 
 * @
 * @Copyright (c) 2026 by konodoki, All Rights Reserved. 
 */
#include "iostream"
#include "sndfile.h"
#include "AudioDevice.h"
#include <cstdint>
#include <cstdio>
#define SAMPLE_RATE 16000
#define FRAME_SIZE 480
int main(int argc, char **argv)
{
    Pa_Initialize();
    //打开输入wav文件
    SNDFILE *inout_sndfile,*output_sndfile;
    SF_INFO sfinfo;
    sfinfo.samplerate = SAMPLE_RATE;
    sfinfo.channels = 1;
    sfinfo.format = SF_FORMAT_WAV | SF_FORMAT_PCM_16;
    sfinfo.frames = 0;
    inout_sndfile = sf_open("wavs/test.wav", SFM_READ, &sfinfo);
    if (!inout_sndfile) {
        std::cout << "无法打开wav文件" << std::endl;
        return 1;
    }
    //打开输出wav文件
    sfinfo.samplerate = SAMPLE_RATE;
    sfinfo.channels = 1;
    sfinfo.format = SF_FORMAT_WAV | SF_FORMAT_PCM_16;
    sfinfo.frames = 0;
    output_sndfile = sf_open("wavs/result.wav", SFM_WRITE, &sfinfo);
    if (!output_sndfile) {
        std::cout << "无法创建wav文件" << std::endl;
        return 1;
    }
    int cnt;
    konodoki::AudioDevice audio(SAMPLE_RATE,FRAME_SIZE,17,true,[output_sndfile,&cnt](bool isSpeech,int16_t *micro,size_t frameSize){
        if(!isSpeech)return;
        printf("处理一帧数据 %d %d\r\n",isSpeech,cnt++);
        sf_write_short(output_sndfile,micro, frameSize);
    });
    int16_t buf[FRAME_SIZE];
    while (true) {
        while (audio.getPlayingSize() > 2* FRAME_SIZE) {}
        size_t read_size = sf_read_short(inout_sndfile, buf, FRAME_SIZE);
        audio.write(buf, read_size);
        if(read_size < FRAME_SIZE){
            printf("播放完毕\r\n");
            break;
        }
    }
    Pa_Terminate();
    return 0;
}