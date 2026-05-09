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
#include "boost/json/fwd.hpp"
#include "boost/json/parse.hpp"
#include "iostream"
#include "voice_dialog/VoiceDialog.hpp"
#include "portaudio.h"
#include <memory>
#include <string>
#include <unistd.h>
#include <vector>
#include <fstream>
#include <unordered_map>
#include <boost/json.hpp>
#include <boost/program_options.hpp>
std::unordered_map<std::string, std::vector<std::string>> reply_map;
std::unordered_map<std::string, std::vector<std::string>>
tag_invoke(const boost::json::value &jv)
{
    std::unordered_map<std::string, std::vector<std::string>> result;

    if (!jv.is_object()) {
        return result;
    }

    const auto &obj = jv.as_object();
    auto it = obj.find("custom_reply");

    if (it == obj.end() || !it->value().is_array()) {
        return result;
    }

    for (const auto &elem : it->value().as_array()) {
        if (!elem.is_object())
            continue;

        const auto &reply_obj = elem.as_object();

        // 提取user
        std::string user;
        auto user_it = reply_obj.find("user");
        if (user_it != reply_obj.end() && user_it->value().is_string()) {
            user = boost::json::value_to<std::string>(user_it->value());
        }

        // 提取reply
        std::vector<std::string> reply;
        auto reply_it = reply_obj.find("reply");
        if (reply_it != reply_obj.end() && reply_it->value().is_array()) {
            for (auto &item : reply_it->value().as_array()) {
                if (item.is_string()) {
                    reply.push_back(boost::json::value_to<std::string>(item));
                }
            }
            if (reply.size() < 2) {
                std::cout << "自定义回复设置失败[" << user
                          << "]：至少需要两段话" << std::endl;
            }
        }

        // 只有当user和reply非空时才添加到map
        if (!user.empty() && reply.size() >= 2) {
            result[user] = reply;
        }
    }

    return result;
}
void response_cb(const std::string &modelresponse)
{
}

/***
 * @description: 可以根据用户说的话自定义回复
 * @param session 语音后端抽象接口，与厂商无关
 */
bool custom_reply(const std::string &userquery,
                  std::shared_ptr<konodoki::IVoiceDialogSession> session)
{
    if (reply_map.find(userquery) != reply_map.end()) {
        std::cout << "[找到自定义回复]" << std::endl;
        std::vector<std::string> replys = reply_map[userquery];
        for (int i = 0; i < replys.size(); i++) {
            bool start = (i == 0);
            bool end = (i == (replys.size() - 1));
            session->push_tts_text(start, end, replys[i]);
        }
        return true;
    }
    return false;
}
std::shared_ptr<konodoki::VoiceDialog> voice_dialog;
std::string reply_file = "config/custom_reply.json";
void signal_handler(int signal)
{
    if (signal == SIGINT) {
        voice_dialog->Stop();
        std::cout << "程序结束!" << std::endl;
        LOG(INFO) << voice_dialog->session->usage_report();
        std::cout << voice_dialog->session->usage_report() << std::endl;
    }
}
int main(int argc, char **argv)
{
    //命令行选项
    boost::program_options::options_description desc("Allowed options");
    desc.add_options()
    ("help", "produce help message")
    ("save","save result in wavs/")
    ("hello",boost::program_options::value<std::string>(),"say hello")
    ("config", boost::program_options::value<std::string>()
                   ->default_value("config/doubao.json"),
     "voice dialog config")
    ("session", boost::program_options::value<std::string>(),
     "legacy session config override");

    boost::program_options::variables_map vm;
    boost::program_options::store(
        boost::program_options::parse_command_line(argc, argv, desc), vm);
    boost::program_options::notify(vm);

    if (vm.count("help")) {
        std::cout << desc << "\n";
        return 1;
    }
    bool save_result = false;
    if (vm.count("save")) {
        save_result = true;
    }
    std::string hello = "";
    if(vm.count("hello")){
        hello = vm["hello"].as<std::string>();
        std::cout << "打招呼："<<hello<<std::endl;
    }
    std::string config_file = vm["config"].as<std::string>();
    //日志
    FLAGS_minloglevel = 0;
    FLAGS_stderrthreshold = 2;
    FLAGS_logtostderr = false;
    FLAGS_alsologtostderr = false;
    FLAGS_colorlogtostderr = 1;
    FLAGS_log_dir = "logs";
    using namespace std::chrono_literals;
    nglog::EnableLogCleaner(24h * 3);
    nglog::InitializeLogging(argv[0]);
    //加载自定义回复
    std::ifstream reply_ifs(reply_file);
    std::string content((std::istreambuf_iterator<char>(reply_ifs)),
                        std::istreambuf_iterator<char>());
    auto reply_array = boost::json::parse(content);
    reply_map = tag_invoke(reply_array);
    std::cout << "自定义回复大小: " << reply_map.size() << "\n";
    for (const auto &pair : reply_map) {
        std::cout << "user: '" << pair.first << "' -> reply: '";
        for (auto &rply : pair.second) {
            std::cout << rply << " ";
        }
        std::cout << "'" << std::endl;
    }
    //主程序
    std::signal(SIGINT, signal_handler);
    konodoki::VoiceDialogOptions options(save_result, custom_reply,
                                         response_cb, hello);
    if (vm.count("session")) {
        voice_dialog = std::make_shared<konodoki::VoiceDialog>(
            config_file, vm["session"].as<std::string>(), std::move(options));
    } else {
        voice_dialog = std::make_shared<konodoki::VoiceDialog>(
            config_file, std::move(options));
    }
    voice_dialog->Run();
    return 0;
}
