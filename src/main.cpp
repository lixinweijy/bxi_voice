/***
 * @Author: konodoki 1326898804@qq.com
 * @Date: 2026-03-02 13:02:14
 * @LastEditors: konodoki 1326898804@qq.com
 * @LastEditTime: 2026-03-04 14:50:02
 * @FilePath: /bxi-voice/src/main.cpp
 * @Description:
 * @
 * @Copyright (c) 2026 by konodoki, All Rights Reserved.
 */
#include "iostream"
#include "voice_dialog/VoiceDialog.hpp"
#include "portaudio.h"
#include "CpuTemperatureMonitor.hpp"
#include "TemperatureAlarmSchedule.hpp"
#include <atomic>
#include <chrono>
#include <cmath>
#include <csignal>
#include <memory>
#include <stdexcept>
#include <string>
#include <thread>
#include <unistd.h>
#include <vector>
#include <fstream>
#include <iomanip>
#include <sstream>
#include <ng-log/logging.h>
#include <unordered_map>
#include <nlohmann/json.hpp>

namespace
{
struct CliOptions {
    bool help{ false };
    bool save_result{ false };
    std::string hello;
    std::string config_file{ "config/bxi.json" };
    std::string session_file;
};

void print_usage(char const *program)
{
    std::cout << "Usage: " << program << " [options]\n"
              << "  --help              show this help message\n"
              << "  --save              save result in wavs/\n"
              << "  --hello <text>      say hello\n"
              << "  --config <path>     voice dialog config (default: config/bxi.json)\n"
              << "  --session <path>    session config override\n";
}

CliOptions parse_cli(int argc, char **argv)
{
    CliOptions opts;
    for (int i = 1; i < argc; ++i) {
        std::string arg = argv[i];
        auto require_value = [&](char const *name) -> std::string {
            if (i + 1 >= argc) {
                throw std::runtime_error(std::string(name) + " requires a value");
            }
            return argv[++i];
        };

        if (arg == "--help" || arg == "-h") {
            opts.help = true;
        } else if (arg == "--save") {
            opts.save_result = true;
        } else if (arg == "--hello") {
            opts.hello = require_value("--hello");
        } else if (arg == "--config") {
            opts.config_file = require_value("--config");
        } else if (arg == "--session") {
            opts.session_file = require_value("--session");
        } else {
            throw std::runtime_error("unknown option: " + arg);
        }
    }
    return opts;
}
}

std::unordered_map<std::string, std::vector<std::string>> reply_map;
std::unordered_map<std::string, std::vector<std::string>>
tag_invoke(const nlohmann::json &jv)
{
    std::unordered_map<std::string, std::vector<std::string>> result;

    if (!jv.is_object()) {
        return result;
    }

    const auto &obj = jv;
    auto it = obj.find("custom_reply");

    if (it == obj.end() || !it->is_array()) {
        return result;
    }

    for (const auto &elem : *it) {
        if (!elem.is_object())
            continue;

        const auto &reply_obj = elem;

        // 提取user
        std::string user;
        auto user_it = reply_obj.find("user");
        if (user_it != reply_obj.end() && user_it->is_string()) {
            user = user_it->get<std::string>();
        }

        // 提取reply
        std::vector<std::string> reply;
        auto reply_it = reply_obj.find("reply");
        if (reply_it != reply_obj.end() && reply_it->is_array()) {
            for (auto &item : *reply_it) {
                if (item.is_string()) {
                    reply.push_back(item.get<std::string>());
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

void status_cb(const std::string &status)
{
    std::cout << status << std::endl;
}

void wait_for_user_cb()
{
    std::string ignored;
    std::getline(std::cin, ignored);
}

/***
 * @description: 可以根据用户说的话自定义回复
 * @param session 语音后端抽象接口，与厂商无关
 */
bool custom_reply(const std::string &userquery,
                  konodoki::voice_dialog::VoiceDialogCommandSink &commands)
{
    if (reply_map.find(userquery) != reply_map.end()) {
        std::cout << "[找到自定义回复]" << std::endl;
        std::vector<std::string> replys = reply_map[userquery];
        for (int i = 0; i < replys.size(); i++) {
            bool start = (i == 0);
            bool end = (i == (replys.size() - 1));
            commands.send_tts_text(start, end, replys[i]);
        }
        return true;
    }
    return false;
}
std::shared_ptr<konodoki::VoiceDialog> voice_dialog;
std::string reply_file = "config/custom_reply.json";
volatile std::sig_atomic_t shutdown_signal = 0;

void signal_handler(int signal_number)
{
    if (shutdown_signal != 0) {
        // Graceful shutdown is already in progress. A second signal is an
        // explicit request to leave immediately; _exit is signal-safe.
        _exit(128 + signal_number);
    }
    shutdown_signal = signal_number;
}
int main(int argc, char **argv)
{
    CliOptions cli;
    try {
        cli = parse_cli(argc, argv);
    } catch (std::exception const &e) {
        std::cerr << e.what() << std::endl;
        print_usage(argv[0]);
        return 1;
    }

    if (cli.help) {
        print_usage(argv[0]);
        return 0;
    }
    if(!cli.hello.empty()){
        std::cout << "打招呼："<<cli.hello<<std::endl;
    }
    //日志
    FLAGS_minloglevel = 1;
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
    auto reply_array = nlohmann::json::parse(content);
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
    std::signal(SIGTERM, signal_handler);
    konodoki::VoiceDialogOptions options(cli.save_result, custom_reply,
                                         response_cb, cli.hello);
    options.status_cb = status_cb;
    options.wait_for_user_cb = wait_for_user_cb;
    std::atomic<bool> run_finished{ false };
    std::thread shutdown_thread;
    int exit_code = 0;
    try {
        std::ifstream config_stream(cli.config_file);
        const auto config = nlohmann::json::parse(config_stream);
        const double alarm_threshold_c =
            config.value("cpu_temperature", nlohmann::json::object())
                .value("alarm_threshold_c", 60.0);
        if (!std::isfinite(alarm_threshold_c))
            throw std::runtime_error("cpu_temperature.alarm_threshold_c must be finite");

        if (!cli.session_file.empty()) {
            voice_dialog = std::make_shared<konodoki::VoiceDialog>(
                cli.config_file, cli.session_file, std::move(options));
        } else {
            voice_dialog = std::make_shared<konodoki::VoiceDialog>(
                cli.config_file, std::move(options));
        }

        shutdown_thread = std::thread([&run_finished, alarm_threshold_c]() {
            using namespace std::chrono_literals;
            auto next_temperature_check = std::chrono::steady_clock::now();
            konodoki::TemperatureAlarmSchedule temperature_alarm;
            while (!run_finished.load(std::memory_order_acquire) &&
                   shutdown_signal == 0) {
                const auto now = std::chrono::steady_clock::now();
                if (now >= next_temperature_check) {
                    const auto temperature = konodoki::read_cpu_temperature();
                    if (temperature) {
                        std::ostringstream message;
                        message << std::fixed << std::setprecision(1)
                                << "当前=" << *temperature << "°C，报警阈值="
                                << alarm_threshold_c << "°C";
                        status_cb("[CPU温度] " + message.str());
                        if (temperature_alarm.due(*temperature, now, alarm_threshold_c)) {
                            LOG(ERROR) << "[CPU温度报警] " << message.str();
                            try {
                                voice_dialog->BeepAlarm();
                                status_cb("[CPU温度蜂鸣报警] 已排队：滴滴滴");
                            } catch (std::exception const &e) {
                                LOG(ERROR) << "[CPU温度蜂鸣报警] " << e.what();
                            }
                        }
                    } else {
                        LOG(ERROR) << "[CPU温度] 无法读取 CPU/SoC 温度传感器";
                    }
                    next_temperature_check = now + 1s;
                }
                std::this_thread::sleep_for(20ms);
            }
            if (shutdown_signal != 0) {
                std::cerr << "收到退出信号，正在停止程序；再次 Ctrl+C 可强制退出"
                          << std::endl;
                auto dialog = voice_dialog;
                if (dialog)
                    dialog->Stop();
            }
        });
        voice_dialog->Run();
    } catch (std::exception const &e) {
        std::cerr << "运行失败: " << e.what() << std::endl;
        exit_code = 1;
    }
    run_finished.store(true, std::memory_order_release);
    if (shutdown_thread.joinable())
        shutdown_thread.join();
    voice_dialog.reset();
    return exit_code;
}
