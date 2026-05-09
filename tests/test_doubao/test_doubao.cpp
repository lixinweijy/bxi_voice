/*** 
 * @Author: konodoki 1326898804@qq.com
 * @Date: 2026-03-03 12:40:30
 * @LastEditors: konodoki 1326898804@qq.com
 * @LastEditTime: 2026-03-04 14:42:40
 * @FilePath: /awsome_doubao2/tests/test_doubao/test_doubao.cpp
 * @Description: 
 * @
 * @Copyright (c) 2026 by konodoki, All Rights Reserved. 
 */
#include "iostream"
#include "voice_dialog/VoiceDialog.hpp"
#include "portaudio.h"
#include <unistd.h>
int main(int argc,char **argv){
    FLAGS_minloglevel = 0;
    FLAGS_stderrthreshold = 2;
    FLAGS_logtostderr = false;
    FLAGS_alsologtostderr = false;
    FLAGS_colorlogtostderr = 1;
    FLAGS_log_dir = "logs";
    using namespace std::chrono_literals;
    nglog::EnableLogCleaner(24h * 3);
    nglog::InitializeLogging(argv[0]);
    konodoki::VoiceDialog voice_dialog("config/doubao.json",
                                       "config/session.json");
    voice_dialog.Run();
    return 0;
}
