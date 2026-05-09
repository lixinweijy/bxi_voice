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

boost::json::value mcp_text_result(std::string text, bool is_error = false)
{
    boost::json::object content_item;
    content_item["type"] = "text";
    content_item["text"] = std::move(text);

    boost::json::array content;
    content.emplace_back(std::move(content_item));

    boost::json::object result;
    result["content"] = std::move(content);
    result["isError"] = is_error;
    return result;
}

int json_int_or(boost::json::object const &obj, char const *key, int fallback)
{
    auto *value = obj.if_contains(key);
    if (!value || !value->is_int64())
        return fallback;
    return static_cast<int>(value->as_int64());
}

std::vector<konodoki::VoiceDialogMcpTool> make_default_mcp_tools()
{
    std::vector<konodoki::VoiceDialogMcpTool> tools;

    konodoki::VoiceDialogMcpTool camera;
    camera.name = "self_camera_take_photo";
    camera.description =
        "Take a photo using the device's camera. This tool captures the "
        "current camera frame and returns the image data. You MUST call this "
        "tool when user asks to 'take a photo', 'what do you see', 'describe "
        "what you see', or similar requests. After getting the photo data, "
        "describe what you see in the image. Parameter 'question' is optional, "
        "defaults to 'describe objects seen'.";
    camera.input_schema = boost::json::parse(
        R"({"type":"object","properties":{"question":{"type":"string","description":"Question to guide the photo analysis, e.g., 'describe the objects seen'. Can be empty."}}})");
    camera.handler = [](boost::json::object const &arguments) {
        (void)arguments;
        return mcp_text_result("当前程序还没有接入摄像头采集实现。", true);
    };
    tools.push_back(std::move(camera));

    konodoki::VoiceDialogMcpTool status;
    status.name = "self.get_device_status";
    status.description =
        "Provides the real-time information of the device, including the "
        "current status of the audio speaker, screen, battery, network, etc.\n"
        "Use this tool for: \n"
        "1. Answering questions about current condition (e.g. what is the "
        "current volume of the audio speaker?)\n"
        "2. As the first step to control the device (e.g. turn up / down the "
        "volume of the audio speaker, etc.)";
    status.input_schema =
        boost::json::parse(R"({"type":"object","properties":{}})");
    status.handler = [](boost::json::object const &arguments) {
        (void)arguments;
        return mcp_text_result(
            R"({"audio_speaker":{"volume":50},"screen":{"brightness":80},"network":{"connected":true},"battery":{"charging":false,"level":100}})");
    };
    tools.push_back(std::move(status));

    konodoki::VoiceDialogMcpTool volume;
    volume.name = "self.audio_speaker.set_volume";
    volume.description =
        "Set the volume of the audio speaker. If the current volume is "
        "unknown, you must call `self.get_device_status` tool first and then "
        "call this tool.";
    volume.input_schema = boost::json::parse(
        R"({"type":"object","properties":{"volume":{"type":"integer","minimum":0,"maximum":100}},"required":["volume"]})");
    volume.handler = [](boost::json::object const &arguments) {
        int volume_value = json_int_or(arguments, "volume", 50);
        return mcp_text_result("音量已设置为 " + std::to_string(volume_value));
    };
    tools.push_back(std::move(volume));

    konodoki::VoiceDialogMcpTool brightness;
    brightness.name = "self.screen.set_brightness";
    brightness.description = "Set the brightness of the screen.";
    brightness.input_schema = boost::json::parse(
        R"({"type":"object","properties":{"brightness":{"type":"integer","minimum":0,"maximum":100}},"required":["brightness"]})");
    brightness.handler = [](boost::json::object const &arguments) {
        int brightness_value = json_int_or(arguments, "brightness", 80);
        return mcp_text_result("屏幕亮度已设置为 " +
                               std::to_string(brightness_value));
    };
    tools.push_back(std::move(brightness));

    return tools;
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
    options.mcp_tools = make_default_mcp_tools();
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
