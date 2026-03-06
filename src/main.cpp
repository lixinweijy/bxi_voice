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
#include <memory>
#include <string>
#include <unistd.h>
#include <vector>
void response_cb(const std::string &modelresponse)
{
}
/***
 * @description: 可以根据用户说的话自定义回复
 * @param {string} &userquery 去掉标点的所有内容
 * @param {shared_ptr<konodoki::DoubaoSession>} session
 * @return {*} 是否拦截模型自身的输出内容
 */
bool custom_reply(const std::string &userquery,
                  std::shared_ptr<konodoki::DoubaoSession> session)
{
    if (userquery.compare("自定义回复") == 0) {
        session->ChatTTSText(true, false, "你好");
        session->ChatTTSText(false, true, "我是你老豆（委屈巴巴）");
        return true;
    }
    return false;
}
konodoki::Doubao doubao("config/doubao.json", "config/session.json",
                        custom_reply, response_cb);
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