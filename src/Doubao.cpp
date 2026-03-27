/***
 * @Author: konodoki 1326898804@qq.com
 * @Date: 2026-03-03 12:28:12
 * @LastEditors: konodoki 1326898804@qq.com
 * @LastEditTime: 2026-03-03 12:29:59
 * @FilePath: /awsome_doubao2/src/Doubao.cpp
 * @Description:
 * @
 * @Copyright (c) 2026 by konodoki, All Rights Reserved.
 */
#include "Doubao.hpp"
#include "AudioDevice.hpp"
#include "boost/json/serialize.hpp"
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <iostream>
#include <memory>
#include <sndfile.h>
#include <sstream>
#include <string>
#include <thread>
#include <unistd.h>
#include <vector>
namespace konodoki
{
/* -------------------------------------------------------------------------- */
/*                                    会话管理 */
/* -------------------------------------------------------------------------- */
DoubaoSession::DoubaoSession(boost::json::value &config_jv,
                             DoubaoSessionTTSCb tts_cb,
                             DoubaoSessionCustomReply custom_reply,
                             DoubaoSessionResponseCb response_cb,
                             std::string hello)
    : ctx_(ssl::context::tlsv12_client)
    , ws_(ioc_, ctx_)
    , tts_cb_(tts_cb)
    , custom_reply_(custom_reply)
    , response_cb_(response_cb)
    , session_started_(false)
    , hello_text_(hello)
{
    try {
        boost::json::value ws_connect_config =
            config_jv.at("ws_connect_config");
        boost::json::value header = ws_connect_config.at("headers");

        // 解析域名并连接底层 TCP
        std::string host = ws_connect_config.at("host").as_string().c_str();
        std::string port = ws_connect_config.at("port").as_string().c_str();
        std::string target = ws_connect_config.at("target").as_string().c_str();
        tcp::resolver resolver{ ioc_ };
        auto const results = resolver.resolve(host, port);
        beast::get_lowest_layer(ws_).connect(results);
        if (!SSL_set_tlsext_host_name(ws_.next_layer().native_handle(),
                                      host.c_str())) {
            throw boost::system::system_error(
                static_cast<int>(::ERR_get_error()),
                boost::asio::error::get_ssl_category());
        }
        // SSL 握手
        ws_.next_layer().handshake(ssl::stream_base::client);

        // 设置 WebSocket 握手时的自定义 Header (关键步骤)
        struct HeaderDecorator {
            boost::json::value const &header;
            std::string &logid;

            // 重载 1：处理发送请求 (Request)
            void operator()(boost::beast::websocket::request_type &req) const
            {
                printf("发送连接请求\r\n");

                req.set("X-Api-App-ID",
                        header.at("X-Api-App-ID").as_string().c_str());
                req.set("X-Api-Access-Key",
                        header.at("X-Api-Access-Key").as_string().c_str());
                req.set("X-Api-Resource-Id",
                        header.at("X-Api-Resource-Id").as_string().c_str());
                req.set("X-Api-App-Key",
                        header.at("X-Api-App-Key").as_string().c_str());
                req.set("X-Api-Connect-Id",
                        header.at("X-Api-Connect-Id").as_string().c_str());
                req.set(boost::beast::http::field::user_agent,
                        "BoostBeastClient");
            }

            // 重载 2：处理接收响应 (Response)
            void operator()(boost::beast::websocket::response_type &res) const
            {
                printf("收到连接响应\r\n");
                auto it = res.find("X-Tt-Logid");
                if (it != res.end()) {
                    logid = std::string(it->value());
                }
            }
        };
        std::string logid;
        ws_.set_option(websocket::stream_base::decorator(
            HeaderDecorator{ header, logid }));
        // 执行 WebSocket 握手
        ws_.handshake(host, target);
        LOG(INFO) << "成功连接至火山方舟，LogID: " << logid << std::endl;
    } catch (std::exception const &e) {
        LOG(ERROR) << "握手失败，错误信息: " << e.what() << std::endl;
    }
    ReadLoop();
}
std::string DoubaoSession::getUsage()
{
    std::stringstream ss;
    ss << std::endl
       << "[消耗统计]" << std::endl
       << "输入: 文本(" << in_text_token_sum << ") 音频(" << in_audio_token_sum
       << ")" << std::endl
       << "输出: 文本(" << out_text_token_sum << ") 音频("
       << out_audio_token_sum << ")" << std::endl
       << "总共消耗Tokens:"
       << in_text_token_sum + in_audio_token_sum + out_text_token_sum +
              out_audio_token_sum
       << std::endl;
    ss << "缓存命中: " << cached_text_token_sum;
    return ss.str();
}
void DoubaoSession::run()
{
    try {
        ioc_.run();
    } catch (const std::exception &e) {
        LOG(ERROR) << "IO 上下文运行异常: " << e.what();
    }
}
void DoubaoSession::stop()
{
    beast::error_code ec;
    ws_.close(websocket::close_code::normal, ec);
    if (ec) {
        LOG(ERROR) << "WebSocket 关闭失败: " << ec.message();
    }
    ws_.next_layer().next_layer().socket().close(ec);
    ioc_.stop();
    thread_pool_.join();
}
void DoubaoSession::ReadLoop()
{
    ws_.async_read(buffer_, [this](beast::error_code ec,
                                   std::size_t bytes_transferred) {
        if (ec) {
            std::cerr << "连接断开: " << ec.message() << std::endl;
            return;
        }
        // 解析包
        DoubaoBinaryPacket p = solvePacket(buffer_);
        // 继续读取下一帧
        ReadLoop();
        net::post(strand_,
                  [this, p = std::move(p)]() mutable { HandlePacket(p); });
    });
}
void DoubaoSession::HandlePacket(const DoubaoBinaryPacket &p)
{
    if (p.header.MessageTypeSpecificFlags != 4) {
        return;
    }
    //回调
    int event_id = p.option.event;
    auto it = DOUBAO_EVENT_MAP.find(event_id);
    std::string event_name = (it != DOUBAO_EVENT_MAP.end()) ? it->second :
                                                              "未知事件";
    LOG(INFO) << std::endl
              << "[收到事件] ID: " << event_id << " | 名称: " << event_name;
    LOG(INFO) << std::endl << p.toString();
    switch (event_id) {
    case 150: //会话启动
    {
        session_started_ = true;
        //提取其中的dialog id
        try {
            std::string json_str(p.payload.begin(), p.payload.end());
            boost::json::value jv = boost::json::parse(json_str);
            if (jv.is_object()) {
                auto const &obj = jv.as_object();
                if (obj.contains("dialog_id")) {
                    std::string sid =
                        boost::json::value_to<std::string>(obj.at("dialog_id"));
                    dialog_id = sid;
                    LOG(INFO) << "Dialog_id ID: " << sid << std::endl;
                    std::cout << "[会话启动]" << std::endl
                              << "Dialog_id ID: " << sid << std::endl;
                }
            }
        } catch (const std::exception &e) {
            LOG(ERROR) << "异常: " << e.what() << std::endl;
        }
        if (!hello_text_.empty()) {
            SayHello(hello_text_);
        }
        break;
    }
    case 152: //会话结束
    {
        LOG(INFO) << "[会话结束]" << std::endl
                  << "Dialog_id ID: " << dialog_id << std::endl;
        std::cout << "[会话结束]" << std::endl
                  << "Dialog_id ID: " << dialog_id << std::endl;
        session_started_ = false;
        break;
    }
    case 154: //用量信息
    {
        try {
            std::string json_str(p.payload.begin(), p.payload.end());
            auto jv = boost::json::parse(json_str);
            auto const &obj = jv.as_object();
            if (obj.contains("usage")) {
                auto const &usage = obj.at("usage").as_object();
                auto get_val = [&](const char *key) {
                    return usage.contains(key) ? usage.at(key).as_int64() : 0;
                };
                int64_t in_text = get_val("input_text_tokens");
                int64_t in_audio = get_val("input_audio_tokens");
                int64_t out_text = get_val("output_text_tokens");
                int64_t out_audio = get_val("output_audio_tokens");
                in_text_token_sum += in_text;
                in_audio_token_sum += in_audio;
                out_text_token_sum += out_text;
                out_audio_token_sum += out_audio;
                LOG(INFO) << std::endl
                          << "[消耗统计]" << std::endl
                          << "输入: 文本(" << in_text << ") 音频(" << in_audio
                          << ")" << std::endl
                          << "输出: 文本(" << out_text << ") 音频(" << out_audio
                          << ")" << std::endl
                          << "总共消耗Tokens:"
                          << in_text + in_audio + out_text + out_audio;
                std::cout << std::endl
                          << "[消耗统计]" << std::endl
                          << "输入: 文本(" << in_text << ") 音频(" << in_audio
                          << ")" << std::endl
                          << "输出: 文本(" << out_text << ") 音频(" << out_audio
                          << ")" << std::endl
                          << "总共消耗Tokens:"
                          << in_text + in_audio + out_text + out_audio
                          << std::endl;
                // 缓存命中可视化
                if (usage.contains("cached_text_tokens")) {
                    int64_t cache = get_val("cached_text_tokens");
                    LOG(INFO) << "缓存命中: " << cache;
                    std::cout << "缓存命中: " << cache << std::endl;
                    cached_text_token_sum += cache;
                }
            }
        } catch (const std::exception &e) {
            LOG(ERROR) << "Usage 解析失败: " << e.what();
        }
        break;
    }
    case 350: //合成音频的起始事件
    {
        if (sentence_wait_ > 0) {
            sentence_wait_--;
        }
        static const std::unordered_map<std::string, std::string> type_map = {
            { "audit_content_risky", "安全审核拦截" },
            { "chat_tts_text", "客户文本合成" },
            { "network", "联网搜索音频" },
            { "external_rag", "外部知识库RAG" },
            { "sing", "歌唱模式音频" },
            { "default", "普通闲聊回复" }
        };
        try {
            std::string json_str(p.payload.begin(), p.payload.end());
            boost::json::value jv = boost::json::parse(json_str);
            if (!jv.is_object()) {
                throw std::runtime_error("JSON is not an object");
            }
            auto const &obj = jv.as_object();
            std::string type_raw = "unknown";
            if (auto *val = obj.if_contains("tts_type")) {
                type_raw = boost::json::value_to<std::string>(*val);
            }
            std::string text_preview = "unknown";
            if (auto *val = obj.if_contains("text")) {
                text_preview = boost::json::value_to<std::string>(*val);
            }
            std::string type_text;
            auto it = type_map.find(type_raw);
            type_text = (it != type_map.end()) ? it->second :
                                                 ("❓ [未知: " + type_raw + "]");
            std::string is_blocked =
                (sentence_wait_ == 1) ? "[被用户自定义回复拦截]" : "";

            // 可视化输出
            std::string log_msg = "[合成音频开始]" + is_blocked + "\n" +
                                  type_text + ": " + text_preview;
            LOG(INFO) << log_msg;
            std::cout << "\n" << log_msg << std::endl;

        } catch (const std::exception &e) {
            LOG(ERROR) << "解析 JSON 失败: " << e.what() << " | 原始数据: "
                       << std::string(p.payload.begin(), p.payload.end());
        }
        break;
    }
    case 351: //合成音频的分句结束事件
    {
        std::string json_str(p.payload.begin(), p.payload.end());
        LOG(INFO) << json_str << std::endl;
        std::cout << "[合成音频分句结束]" << std::endl;
        break;
    }
    case 352: //返回模型生成的音频数据
    {
        if (sentence_wait_ <= 0)
            tts_cb_(p.payload);
        break;
    }
    case 450: //首字返回的事件
    {
        std::cout << "[用户开始说话]" << std::endl;
        if (interrup_speaker_fuc_ != nullptr) {
            interrup_speaker_fuc_();
        }
        if (ChatResponse_stream_.str().size() > 0) {
            std::string is_blocked =
                (sentence_wait_ == 1) ? "[被用户自定义回复拦截]" : "";
            LOG(INFO) << std::endl
                      << "[模型回复]" << is_blocked << std::endl
                      << ChatResponse_stream_.str() << std::endl;
            std::cout << "\n"
                      << "[模型回复]" << is_blocked << std::endl
                      << ChatResponse_stream_.str() << std::endl;
            std::stringstream().swap(ChatResponse_stream_);
        }
        break;
    }
    case 451: //模型识别出用户说话的文本内容
    {
        try {
            std::string json_str(p.payload.begin(), p.payload.end());
            boost::json::value jv = boost::json::parse(json_str);
            if (jv.is_object()) {
                auto const &obj = jv.as_object();
                if (obj.contains("results")) {
                    auto const &results_array = obj.at("results").as_array();
                    for (auto const &item : results_array) {
                        if (item.is_object()) {
                            auto const &obj = item.as_object();
                            std::string text =
                                boost::json::value_to<std::string>(
                                    obj.at("text"));
                            bool is_interim = obj.at("is_interim").as_bool();
                            std::cout << "\r" << text << std::flush;
                            if (is_interim) {
                                ASR_stream_.str(text);
                            }
                        }
                    }
                }
            }
        } catch (const std::exception &e) {
            LOG(ERROR) << "异常: " << e.what() << std::endl;
        }
        break;
    }
    case 459: //模型认为用户说话结束的事件
    {
        LOG(INFO) << std::endl
                  << "[用户问题]" << std::endl
                  << ASR_stream_.str() << std::endl;
        if (custom_reply_) {
            custom_reply_(ASR_stream_.str());
        }
        std::stringstream().swap(ASR_stream_);
        break;
    }
    case 550: //模型回复的文本内容
    {
        try {
            std::string json_str(p.payload.begin(), p.payload.end());
            boost::json::value jv = boost::json::parse(json_str);
            if (jv.is_object()) {
                auto const &obj = jv.as_object();
                if (obj.contains("content")) {
                    std::string content =
                        boost::json::value_to<std::string>(obj.at("content"));
                    ChatResponse_stream_ << content;
                }
            }
        } catch (const std::exception &e) {
            LOG(ERROR) << "异常: " << e.what() << std::endl;
        }
        break;
    }
    case 559: //模型回复文本结束事件
    {
        std::string is_blocked =
            (sentence_wait_ == 1) ? "[被用户自定义回复拦截]" : "";
        LOG(INFO) << std::endl
                  << "[模型回复]" << is_blocked << std::endl
                  << ChatResponse_stream_.str() << std::endl;
        std::cout << "\n"
                  << "[模型回复]" << is_blocked << std::endl
                  << ChatResponse_stream_.str() << std::endl;
        if (response_cb_) {
            response_cb_(ChatResponse_stream_.str());
        }
        std::stringstream().swap(ChatResponse_stream_);
        break;
    }
    default: {
        LOG(WARNING)
            << std::endl
            << "[未处理的事件] ID: " << event_id << " | 名称: " << event_name;
        break;
    }
    }
}
void DoubaoSession::StartConnection()
{
    //开始连接包
    DoubaoBinaryPacket start_connection_packet = {
        .header = { .ProtocolVersion = 0b0001,
                    .HeaderSize = 0b0001,
                    .MessageType = 0b0001,
                    .MessageTypeSpecificFlags = 0b0100,
                    .SerializationMethod = 0b0001,
                    .CompressionMethod = 0b0000,
                    .Reserved = 0 },
        .option = { .event = 1, .connect_id_size = 0 },
        .payload_size = 2,
        .payload = { '{', '}' }
    };
    std::vector<uint8_t> bytes = start_connection_packet.toBinary();
    ws_.write(boost::asio::buffer(bytes));
}
void DoubaoSession::FinishConnection()
{
    //结束连接包
    DoubaoBinaryPacket finish_connection_packet = {
        .header = { .ProtocolVersion = 0b0001,
                    .HeaderSize = 0b0001,
                    .MessageType = 0b0001,
                    .MessageTypeSpecificFlags = 0b0100,
                    .SerializationMethod = 0b0001,
                    .CompressionMethod = 0b0000,
                    .Reserved = 0 },
        .option = { .event = 2, .connect_id_size = 0 },
        .payload_size = 2,
        .payload = { '{', '}' }
    };
    std::vector<uint8_t> bytes = finish_connection_packet.toBinary();
    ws_.write(boost::asio::buffer(bytes));
}
void DoubaoSession::StartSession(boost::json::value &session_jv,
                                 std::function<void(void)> interrup_speaker_fuc)
{
    interrup_speaker_fuc_ = interrup_speaker_fuc;
    boost::uuids::random_generator gen;
    boost::uuids::uuid u = gen();
    session_id = boost::uuids::to_string(u);
    //开始会话包
    DoubaoBinaryPacket start_session_packet = {
        .header = { .ProtocolVersion = 0b0001,
                    .HeaderSize = 0b0001,
                    .MessageType = 0b0001,
                    .MessageTypeSpecificFlags = 0b0100,
                    .SerializationMethod = 0b0001,
                    .CompressionMethod = 0b0000,
                    .Reserved = 0 },
        .option = { .event = 100 },
        .payload_size = 0,
        .payload = {}
    };
    // session id
    start_session_packet.option.session_id.assign(session_id.begin(),
                                                  session_id.end());
    start_session_packet.option.session_id_size =
        static_cast<uint32_t>(start_session_packet.option.session_id.size());
    //配置
    std::string json_str = boost::json::serialize(session_jv);
    start_session_packet.payload.assign(json_str.begin(), json_str.end());
    start_session_packet.payload_size =
        static_cast<uint32_t>(start_session_packet.payload.size());
    std::vector<uint8_t> bytes = start_session_packet.toBinary();
    ws_.write(boost::asio::buffer(bytes));
}
void DoubaoSession::FinishSession()
{
    interrup_speaker_fuc_ = nullptr;
    //结束连接包
    DoubaoBinaryPacket finish_session_packet = { .header = { .ProtocolVersion = 0b0001,
                                                   .HeaderSize = 0b0001,
                                                   .MessageType = 0b0001,
                                                   .MessageTypeSpecificFlags =
                                                       0b0100,
                                                   .SerializationMethod =
                                                       0b0001,
                                                   .CompressionMethod = 0b0000,
                                                   .Reserved = 0 },
                                       .option = {
                                            .event = 102,
                                       },
                                    .payload_size=2,
                                .payload={'{','}'}};
    // session id
    finish_session_packet.option.session_id.assign(session_id.begin(),
                                                   session_id.end());
    finish_session_packet.option.session_id_size =
        static_cast<uint32_t>(finish_session_packet.option.session_id.size());
    std::vector<uint8_t> bytes = finish_session_packet.toBinary();
    ws_.write(boost::asio::buffer(bytes));
}
void DoubaoSession::SayHello(std::string hello)
{
    if (!session_started_)
        return;
    DoubaoBinaryPacket say_hello_packet = { .header = { .ProtocolVersion = 0b0001,
                                                .HeaderSize = 0b0001,
                                                .MessageType = 0b0001,
                                                .MessageTypeSpecificFlags =
                                                    0b0100,
                                                .SerializationMethod =
                                                    0b0001,
                                                .CompressionMethod = 0b0000,
                                                .Reserved = 0 },
                                    .option = {
                                        .event = 300,
                                    },
                                .payload_size=0,
                            .payload={}};
    // session id
    say_hello_packet.option.session_id.assign(session_id.begin(),
                                              session_id.end());
    say_hello_packet.option.session_id_size =
        static_cast<uint32_t>(say_hello_packet.option.session_id.size());
    //内容
    boost::json::value jv = { { "content", hello } };
    std::string json = boost::json::serialize(jv);
    say_hello_packet.payload.assign(json.begin(), json.end());
    say_hello_packet.payload_size =
        static_cast<uint32_t>(say_hello_packet.payload.size());
    std::vector<uint8_t> bytes = say_hello_packet.toBinary();
    ws_.write(boost::asio::buffer(bytes));
}
void DoubaoSession::TaskRequest(int16_t *data, size_t size)
{
    if (!session_started_)
        return;
    DoubaoBinaryPacket task_request_packet = { .header = { .ProtocolVersion = 0b0001,
                                            .HeaderSize = 0b0001,
                                            .MessageType = 0b0010,
                                            .MessageTypeSpecificFlags =
                                                0b0100,
                                            .SerializationMethod =
                                                0b0000,
                                            .CompressionMethod = 0b0000,
                                            .Reserved = 0 },
                                .option = {
                                    .event = 200,
                                },
                            .payload_size=0,
                        .payload={}};
    // session id
    task_request_packet.option.session_id.assign(session_id.begin(),
                                                 session_id.end());
    task_request_packet.option.session_id_size =
        static_cast<uint32_t>(task_request_packet.option.session_id.size());
    //音频内容
    uint8_t *byte_ptr = reinterpret_cast<uint8_t *>(data);
    task_request_packet.payload.assign(byte_ptr,
                                       byte_ptr + (size * sizeof(int16_t)));
    std::vector<uint8_t> bytes = task_request_packet.toBinary();
    boost::asio::post(ioc_, [this, bytes]() {
        beast::error_code ec;
        ws_.write(boost::asio::buffer(bytes), ec);
        if (ec) {
            LOG(ERROR) << "TaskRequest发送失败: " << ec.message();
        }
    });
}
void DoubaoSession::ChatTTSText(bool start, bool end, std::string str)
{
    if (!session_started_)
        return;
    DoubaoBinaryPacket chat_tts_packet = { .header = { .ProtocolVersion = 0b0001,
                                            .HeaderSize = 0b0001,
                                            .MessageType = 0b0001,
                                            .MessageTypeSpecificFlags =
                                                0b0100,
                                            .SerializationMethod =
                                                0b0000,
                                            .CompressionMethod = 0b0000,
                                            .Reserved = 0 },
                                .option = {
                                    .event = 500,
                                },
                            .payload_size=0,
                        .payload={}};
    // session id
    chat_tts_packet.option.session_id.assign(session_id.begin(),
                                             session_id.end());
    chat_tts_packet.option.session_id_size =
        static_cast<uint32_t>(chat_tts_packet.option.session_id.size());
    // json内容
    boost::json::value jv = { { "start", start },
                              { "content", str },
                              { "end", end } };
    std::string json = boost::json::serialize(jv);
    chat_tts_packet.payload.assign(json.begin(), json.end());
    chat_tts_packet.payload_size =
        static_cast<uint32_t>(chat_tts_packet.payload.size());
    std::vector<uint8_t> bytes = chat_tts_packet.toBinary();
    ws_.write(boost::asio::buffer(bytes));
}
void DoubaoSession::ChatTextQuery(std::string str)
{
    if (!session_started_)
        return;
    DoubaoBinaryPacket chat_tts_packet = { .header = { .ProtocolVersion = 0b0001,
                                            .HeaderSize = 0b0001,
                                            .MessageType = 0b0001,
                                            .MessageTypeSpecificFlags =
                                                0b0100,
                                            .SerializationMethod =
                                                0b0000,
                                            .CompressionMethod = 0b0000,
                                            .Reserved = 0 },
                                .option = {
                                    .event = 501,
                                },
                            .payload_size=0,
                        .payload={}};
    // session id
    chat_tts_packet.option.session_id.assign(session_id.begin(),
                                             session_id.end());
    chat_tts_packet.option.session_id_size =
        static_cast<uint32_t>(chat_tts_packet.option.session_id.size());
    // json内容
    boost::json::value jv = { { "content", str } };
    std::string json = boost::json::serialize(jv);
    chat_tts_packet.payload.assign(json.begin(), json.end());
    chat_tts_packet.payload_size =
        static_cast<uint32_t>(chat_tts_packet.payload.size());
    std::vector<uint8_t> bytes = chat_tts_packet.toBinary();
    ws_.write(boost::asio::buffer(bytes));
}
void DoubaoSession::ChatRAGText(std::string str)
{
    if (!session_started_)
        return;
    DoubaoBinaryPacket chat_rag_packet = { .header = { .ProtocolVersion = 0b0001,
                                            .HeaderSize = 0b0001,
                                            .MessageType = 0b0001,
                                            .MessageTypeSpecificFlags =
                                                0b0100,
                                            .SerializationMethod =
                                                0b0000,
                                            .CompressionMethod = 0b0000,
                                            .Reserved = 0 },
                                .option = {
                                    .event = 502,
                                },
                            .payload_size=0,
                        .payload={}};
    // session id
    chat_rag_packet.option.session_id.assign(session_id.begin(),
                                             session_id.end());
    chat_rag_packet.option.session_id_size =
        static_cast<uint32_t>(chat_rag_packet.option.session_id.size());
    // json内容
    boost::json::value jv = { { "external_rag", str } };
    std::string json = boost::json::serialize(jv);
    chat_rag_packet.payload.assign(json.begin(), json.end());
    chat_rag_packet.payload_size =
        static_cast<uint32_t>(chat_rag_packet.payload.size());
    std::vector<uint8_t> bytes = chat_rag_packet.toBinary();
    ws_.write(boost::asio::buffer(bytes));
}
void DoubaoSession::LostOneSentence()
{
    //多线程？
    sentence_wait_ += 2;
}
DoubaoBinaryPacket DoubaoSession::solvePacket(boost::beast::flat_buffer &data)
{
    DoubaoBinaryPacket packet;

    // 辅助函数：安全读取大端序 32 位整数并消耗掉 buffer
    auto peek_be32 = [&](boost::beast::flat_buffer &b) {
        auto cp = b.data(); // 获取当前视图
        const uint8_t *p = static_cast<const uint8_t *>(cp.data());
        uint32_t val = (p[0] << 24) | (p[1] << 16) | (p[2] << 8) | p[3];
        return val;
    };
    auto read_be32 = [&](boost::beast::flat_buffer &b) {
        uint32_t val = peek_be32(b);
        b.consume(4);
        return val;
    };

    /* ------------------- 解析 Header (4B) ------------------- */
    if (data.size() < 4)
        return packet; // 长度保护
    const uint8_t *h_ptr = static_cast<const uint8_t *>(data.data().data());
    packet.header.ProtocolVersion = h_ptr[0] >> 4;
    packet.header.HeaderSize = h_ptr[0] & 0x0f;
    packet.header.MessageType = h_ptr[1] >> 4;
    packet.header.MessageTypeSpecificFlags = h_ptr[1] & 0x0f;
    packet.header.SerializationMethod = h_ptr[2] >> 4;
    packet.header.CompressionMethod = h_ptr[2] & 0x0f;
    packet.header.Reserved = h_ptr[3];
    data.consume(4);

    /* ----------------- 解析 Optional 字段 ------------------ */
    // 根据 Specific Flags 确定第一个 4 字节的含义
    if (data.size() >= 4) {
        uint32_t first_val = read_be32(data);
        uint8_t flags = packet.header.MessageTypeSpecificFlags;

        if (flags == 0x0F) { // 15: Error
            packet.option.sequence = 0;
            packet.option.code = first_val;
            packet.option.event = 0;
        } else if (flags >= 0x00 && flags <= 0x03) { // Sequence 相关
            packet.option.sequence = first_val;
            packet.option.code = 0;
            packet.option.event = 0;
        } else if (flags == 0x04) { // 4: Event
            packet.option.sequence = 0;
            packet.option.code = 0;
            packet.option.event = first_val;
        }
    }

    // 根据文档，如果存在 Event ID，后续可能跟着变长的 ID 字段
    // 注意：Connect ID 和 Session ID 通常都有自己的 size 字段
    if (data.size() >= 4) {
        // 解析变长 ID 的长度
        uint32_t id_size = peek_be32(data); //这个不一定存在，所以得peek一下
        if (id_size > 0 && data.size() >= id_size) {
            std::vector<uint8_t> id_data(id_size);
            boost::asio::buffer_copy(boost::asio::buffer(id_data), data.data());
            // 判断是 Connect ID 还是 Session ID (通常根据 Event 类型判断)
            //  Event 1/2/50/51/52 是 Connect 类，其他是 Session 类
            if (packet.option.event == 1 || packet.option.event == 2 ||
                packet.option.event == 50 || packet.option.event == 51 ||
                packet.option.event == 52) {
                packet.option.connect_id = std::move(id_data);
                data.consume(id_size + 4);
            } else if (packet.option.event != 0) {
                packet.option.session_id = std::move(id_data);
                data.consume(id_size + 4);
            }
        } else {
            LOG(ERROR)
                << "id长度出错 期待：" << id_size << "  ,实际：" << data.size();
        }
    }

    /* ------------------- 解析 Payload ---------------------- */
    if (data.size() >= 4) {
        uint32_t p_size = read_be32(data);
        packet.payload_size = p_size;

        if (p_size > 0 && data.size() >= p_size) {
            packet.payload.resize(p_size);
            boost::asio::buffer_copy(boost::asio::buffer(packet.payload),
                                     data.data());
            data.consume(p_size);
        } else {
            LOG(ERROR) << "Payload长度出错 期待：" << p_size << " ,实际："
                       << data.size();
        }
    } else {
        packet.payload_size = 0;
    }

    /* ---------------------------- 如果存在错误解析错误字符串打印出来
     * --------------------------- */

    if (packet.header.MessageType == 15) {
        LOG(ERROR) << "请求出错了哦"
                   << std::string(packet.payload.begin(), packet.payload.end());
    }

    return packet;
};
/* -------------------------------------------------------------------------- */
/*                                    豆包主类 */
/* -------------------------------------------------------------------------- */
#define SampleRate 16000
#define FrameSize 320 // 20ms
//注意framesize只支持10ms，20ms，30ms。否则vad失效
Doubao::Doubao(std::string config_file, std::string session_file,
               bool save_result, DoubaoCustomReply custom_reply_,
               DoubaoSessionResponseCb response_cb_, std::string hello)
    : config_file_path(config_file)
    , session_file_path(session_file)
    , audio_device_(SampleRate, FrameSize, -1, true,
                    [this](bool isSpeech, AudioDeviceFrameType *micro,
                           size_t frameSize) {
                        Micro_upload(isSpeech, micro, frameSize);
                    })
    , save_result(save_result)
{
    //加载豆包API配置json
    std::ifstream config_ifs(config_file);
    std::string content((std::istreambuf_iterator<char>(config_ifs)),
                        std::istreambuf_iterator<char>());
    config_json = boost::json::parse(content);
    // //加载对话配置JSon
    std::ifstream ifs(session_file);
    std::string session_content((std::istreambuf_iterator<char>(ifs)),
                                std::istreambuf_iterator<char>());
    session_json = boost::json::parse(session_content);
    //打开输出wav文件
    if (save_result) {
        SF_INFO sfinfo;
        sfinfo.samplerate = SampleRate;
        sfinfo.channels = 1;
        sfinfo.format = SF_FORMAT_WAV | SF_FORMAT_PCM_16;
        sfinfo.frames = 0;
        output_sndfile = sf_open("wavs/result.wav", SFM_WRITE, &sfinfo);
        if (!output_sndfile) {
            LOG(ERROR) << "无法创建wav文件" << std::endl;
        }
    }
    tts_frame_buf_ = std::shared_ptr<AudioDeviceFrameType[]>(
        new AudioDeviceFrameType[FrameSize]);
    sample_conver_rate = (float)session_json.at("tts")
                             .at("audio_config")
                             .at("sample_rate")
                             .as_int64() /
                         SampleRate;
    // sample_conver_rate = 24000.0 / 16000.0;
    //初始化豆包会话管理
    sesson = std::make_shared<DoubaoSession>(
        config_json,
        [this](std::vector<uint8_t> ttsdata) { Tts_Callback(ttsdata); },
        [this, custom_reply_](const std::string &user_query) {
            bool has_custom_reply = false;
            has_custom_reply |= Custom_Reply(user_query);
            if (custom_reply_)
                has_custom_reply |= custom_reply_(user_query, sesson);
            if (has_custom_reply) {
                sesson->LostOneSentence();
                ClearSpeakerBuf();
            }
        },
        [this, response_cb_](const std::string &modelresponse) {
            ResponseCb(modelresponse);
            if (response_cb_)
                response_cb_(modelresponse);
        },
        hello);
    sesson->StartConnection();
    sesson->StartSession(session_json, [this]() { ClearSpeakerBuf(); });
    std::thread([this]() {
        while (true) {
            std::vector<AudioDeviceFrameType> buffer;
            {
                std::unique_lock<std::mutex> lock(queue_mtx_);
                queue_cv_.wait(lock, [this] { return !play_queue_.empty(); });
                buffer = std::move(play_queue_.front());
                play_queue_.pop();
            }
            audio_device_.waitPlayingConsumption();
            // 写入音频设备
            audio_device_.write(buffer.data(), buffer.size());
        }
    }).detach();
}
bool Doubao::Custom_Reply(const std::string &userquery)
{
    return false;
}
void Doubao::ResponseCb(const std::string &modelresponse)
{
}
void Doubao::Tts_Callback(std::vector<uint8_t> &ttsdata)
{
    std::vector<uint8_t> tts_16k = downsample(sample_conver_rate, ttsdata);
    std::vector<AudioDeviceFrameType> buffer;
    buffer.resize(tts_16k.size() / 2);
    memcpy(buffer.data(), tts_16k.data(), tts_16k.size());
    {
        std::lock_guard<std::mutex> lock(queue_mtx_);
        play_queue_.push(std::move(buffer));
    }
    queue_cv_.notify_one();
}
void Doubao::Micro_upload(bool isSpeech, AudioDeviceFrameType *micro,
                          size_t frameSize)
{
    static const int delayframes = 50;
    static int not_speech_cnt = 0;
    if (sesson == nullptr)
        return;
    if (isSpeech) {
        if (not_speech_cnt > 0)
            not_speech_cnt -= 2;
    } else {
        if (not_speech_cnt < delayframes)
            not_speech_cnt++;
    }
    if (not_speech_cnt < delayframes) {
        //说话时
        //没说话时发送delayframes包静音
        if (save_result) {
            sf_write_short(output_sndfile, micro, frameSize);
        }
        sesson->TaskRequest(micro, frameSize);
    }
}
void Doubao::ClearSpeakerBuf()
{
    {
        std::lock_guard<std::mutex> lock(queue_mtx_);
        std::queue<std::vector<AudioDeviceFrameType>> empty;
        std::swap(play_queue_, empty);
    }
}
void Doubao::Run()
{
    sesson->run();
}
void Doubao::Stop()
{
    sesson->FinishSession();
    sesson->FinishConnection();
    sesson->stop();
}
Doubao::~Doubao()
{
    sesson->FinishSession();
    sesson->FinishConnection();
}
}