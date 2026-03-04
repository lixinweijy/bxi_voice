/***
 * @Author: konodoki 1326898804@qq.com
 * @Date: 2026-03-02 13:02:14
 * @LastEditors: konodoki 1326898804@qq.com
 * @LastEditTime: 2026-03-04 14:50:02
 * @FilePath: /awsome_doubao2/src/main.cpp
 * @Description:
 * @
 * @Copyright (c) 2026 by konodoki, All Rights Reserved.
 */
#include "iostream"
#include "Doubao.hpp"
#include "portaudio.h"
#include <unistd.h>
konodoki::Doubao doubao("config/doubao.json", "config/session.json");
void signal_handler(int signal)
{
    if (signal == SIGINT) {
        doubao.Stop();
        std::cout << "程序结束" << std::endl;
        LOG(INFO) << doubao.sesson->getUsage();
        std::cout << doubao.sesson->getUsage() << std::endl;
    }
}
int main(int argc, char **argv)
{
    FLAGS_minloglevel = 0;
    FLAGS_stderrthreshold = 2;
    FLAGS_logtostderr = false;
    FLAGS_alsologtostderr = false;
    FLAGS_colorlogtostderr = 1;
    FLAGS_log_dir = "logs";
    using namespace std::chrono_literals;
    nglog::EnableLogCleaner(24h * 3);
    nglog::InitializeLogging(argv[0]);
    std::signal(SIGINT, signal_handler);
    doubao.Run();
    return 0;
}