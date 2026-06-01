#include "voice_dialog/backends/doubao/doubao_event_processor.hpp"

#include "boost/json/serialize.hpp"
#include <boost/uuid/uuid_generators.hpp>
#include <boost/uuid/uuid_io.hpp>
#include <iostream>
#include <ng-log/logging.h>
#include <stdexcept>
#include <unordered_map>

namespace konodoki
{

namespace
{
std::mutex g_plugin_mu;
std::unordered_map<int, DoubaoEventProcessor::EventHandlerMemFn> g_plugins;
} // namespace

void DoubaoEventProcessor::register_event_plugin(int event_id,
                                                 EventHandlerMemFn handler)
{
    std::lock_guard<std::mutex> lock(g_plugin_mu);
    g_plugins[event_id] = handler;
}

const std::unordered_map<int, DoubaoEventProcessor::EventHandlerMemFn> &
DoubaoEventProcessor::default_handlers()
{
    static const std::unordered_map<int, EventHandlerMemFn> kHandlers = {
        { 15, &DoubaoEventProcessor::handle_error },
        { 51, &DoubaoEventProcessor::handle_error },
        { 153, &DoubaoEventProcessor::handle_error },
        { 599, &DoubaoEventProcessor::handle_error },
        { 150, &DoubaoEventProcessor::handle_session_started },
        { 152, &DoubaoEventProcessor::handle_session_finished },
        { 154, &DoubaoEventProcessor::handle_usage_response },
        { 350, &DoubaoEventProcessor::handle_tts_sentence_start },
        { 351, &DoubaoEventProcessor::handle_tts_sentence_end },
        { 352, &DoubaoEventProcessor::handle_tts_audio },
        { 450, &DoubaoEventProcessor::handle_asr_info },
        { 451, &DoubaoEventProcessor::handle_asr_response },
        { 459, &DoubaoEventProcessor::handle_asr_ended },
        { 550, &DoubaoEventProcessor::handle_chat_response },
        { 559, &DoubaoEventProcessor::handle_chat_ended },
    };
    return kHandlers;
}

DoubaoEventProcessor::EventHandlerMemFn
DoubaoEventProcessor::resolve_handler(int event_id)
{
    {
        std::lock_guard<std::mutex> lock(g_plugin_mu);
        auto pit = g_plugins.find(event_id);
        if (pit != g_plugins.end())
            return pit->second;
    }
    auto &defs = default_handlers();
    auto it = defs.find(event_id);
    if (it != defs.end())
        return it->second;
    return nullptr;
}

DoubaoEventProcessor::DoubaoEventProcessor(DoubaoSessionOptions opts)
    : tts_cb_(std::move(opts.on_tts))
    , custom_reply_(std::move(opts.on_custom_reply))
    , response_cb_(std::move(opts.on_response))
    , hello_text_(std::move(opts.hello_text))
{
}

void DoubaoEventProcessor::bind_send(
    std::function<void(const std::vector<uint8_t> &)> sync_send,
    std::function<void(std::vector<uint8_t>)> async_send)
{
    send_sync_ = std::move(sync_send);
    send_async_ = std::move(async_send);
}

void DoubaoEventProcessor::handle_incoming_packet(DoubaoBinaryPacket p)
{
    if (p.header.MessageType == 15) {
        handle_error(p);
        return;
    }
    if (p.header.MessageTypeSpecificFlags != 4) {
        return;
    }
    int event_id = p.option.event;
    auto it_name = DOUBAO_EVENT_MAP.find(event_id);
    std::string event_name =
        (it_name != DOUBAO_EVENT_MAP.end()) ? it_name->second : "未知事件";
    LOG(INFO) << std::endl
              << "[收到事件] ID: " << event_id << " | 名称: " << event_name;
    LOG(INFO) << std::endl << p.toString();

    dispatch_event(event_id, p);
}

void DoubaoEventProcessor::dispatch_event(int event_id,
                                            const DoubaoBinaryPacket &p)
{
    EventHandlerMemFn fn = resolve_handler(event_id);
    if (fn) {
        (this->*fn)(p);
        return;
    }
    auto it_name = DOUBAO_EVENT_MAP.find(event_id);
    std::string event_name =
        (it_name != DOUBAO_EVENT_MAP.end()) ? it_name->second : "未知事件";
    LOG(WARNING)
        << std::endl
        << "[未处理的事件] ID: " << event_id << " | 名称: " << event_name;
}

std::string DoubaoEventProcessor::getUsage() const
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

void DoubaoEventProcessor::LostOneSentence()
{
    sentence_wait_ += 2;
}

void DoubaoEventProcessor::handle_error(const DoubaoBinaryPacket &p)
{
    std::string payload(p.payload.begin(), p.payload.end());
    LOG(ERROR) << "[豆包错误] event=" << p.option.event
               << " code=" << p.option.code
               << (payload.empty() ? "" : " payload=") << payload;
    std::cout << "[豆包错误] event=" << p.option.event
              << " code=" << p.option.code;
    if (!payload.empty())
        std::cout << " payload=" << payload;
    std::cout << std::endl;

    if (!has_session_config_snapshot_) {
        LOG(ERROR) << "[豆包] 没有可用于重启的 session 配置，跳过重启";
        return;
    }
    if (restarting_session_) {
        LOG(WARNING) << "[豆包] 会话正在重启，忽略重复错误事件";
        return;
    }

    restarting_session_ = true;
    try {
        LOG(WARNING) << "[豆包] 发生错误，关闭当前 session 后重新 StartSession";
        std::cout << "[豆包] 发生错误，正在重启当前会话" << std::endl;

        boost::json::value restart_config = session_config_snapshot_;
        auto restart_interrup_speaker_fuc = restart_interrup_speaker_fuc_;

        if (!session_id.empty()) {
            FinishSession();
        } else {
            session_started_ = false;
        }

        std::stringstream().swap(ASR_stream_);
        std::stringstream().swap(ChatResponse_stream_);
        sentence_wait_ = 0;

        StartSession(restart_config, std::move(restart_interrup_speaker_fuc));
    } catch (const std::exception &e) {
        LOG(ERROR) << "[豆包] session 重启失败: " << e.what();
        std::cout << "[豆包] session 重启失败: " << e.what() << std::endl;
    }
    restarting_session_ = false;
}

void DoubaoEventProcessor::handle_session_started(const DoubaoBinaryPacket &p)
{
    session_started_ = true;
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
}

void DoubaoEventProcessor::handle_session_finished(const DoubaoBinaryPacket &p)
{
    (void)p;
    LOG(INFO) << "[会话结束]" << std::endl
              << "Dialog_id ID: " << dialog_id << std::endl;
    std::cout << "[会话结束]" << std::endl
              << "Dialog_id ID: " << dialog_id << std::endl;
    session_started_ = false;
}

void DoubaoEventProcessor::handle_usage_response(const DoubaoBinaryPacket &p)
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
}

void DoubaoEventProcessor::handle_tts_sentence_start(
    const DoubaoBinaryPacket &p)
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

        std::string log_msg =
            "[合成音频开始]" + is_blocked + "\n" + type_text + ": " + text_preview;
        LOG(INFO) << log_msg;
        std::cout << "\n" << log_msg << std::endl;

    } catch (const std::exception &e) {
        LOG(ERROR) << "解析 JSON 失败: " << e.what() << " | 原始数据: "
                   << std::string(p.payload.begin(), p.payload.end());
    }
}

void DoubaoEventProcessor::handle_tts_sentence_end(const DoubaoBinaryPacket &p)
{
    std::string json_str(p.payload.begin(), p.payload.end());
    LOG(INFO) << json_str << std::endl;
    std::cout << "[合成音频分句结束]" << std::endl;
}

void DoubaoEventProcessor::handle_tts_audio(const DoubaoBinaryPacket &p)
{
    if (sentence_wait_ <= 0 && tts_cb_) {
        tts_cb_(p.payload);
    }
}

void DoubaoEventProcessor::handle_asr_info(const DoubaoBinaryPacket &p)
{
    (void)p;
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
}

void DoubaoEventProcessor::handle_asr_response(const DoubaoBinaryPacket &p)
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
                        auto const &result_obj = item.as_object();
                        std::string text = boost::json::value_to<std::string>(
                            result_obj.at("text"));
                        bool is_interim = result_obj.at("is_interim").as_bool();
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
}

void DoubaoEventProcessor::handle_asr_ended(const DoubaoBinaryPacket &p)
{
    (void)p;
    LOG(INFO) << std::endl
              << "[用户问题]" << std::endl
              << ASR_stream_.str() << std::endl;
    if (custom_reply_) {
        custom_reply_(ASR_stream_.str());
    }
    std::stringstream().swap(ASR_stream_);
}

void DoubaoEventProcessor::handle_chat_response(const DoubaoBinaryPacket &p)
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
}

void DoubaoEventProcessor::handle_chat_ended(const DoubaoBinaryPacket &p)
{
    (void)p;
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
}

void DoubaoEventProcessor::StartConnection()
{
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
    if (send_sync_)
        send_sync_(bytes);
}

void DoubaoEventProcessor::RestartConnectionAndSession()
{
    LOG(WARNING) << "[豆包] WebSocket 已重连，重新 StartConnection/StartSession";

    std::stringstream().swap(ASR_stream_);
    std::stringstream().swap(ChatResponse_stream_);
    sentence_wait_ = 0;

    StartConnection();
    if (!has_session_config_snapshot_) {
        LOG(ERROR) << "[豆包] 没有可用于重启的 session 配置，跳过 StartSession";
        return;
    }

    boost::json::value restart_config = session_config_snapshot_;
    StartSession(restart_config, restart_interrup_speaker_fuc_);
}

void DoubaoEventProcessor::FinishConnection()
{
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
    if (send_sync_)
        send_sync_(bytes);
}

void DoubaoEventProcessor::StartSession(
    boost::json::value &session_jv,
    std::function<void(void)> interrup_speaker_fuc)
{
    //判断之前是否连接过了dialog，是的话继承上下文
    auto &obj = session_jv.as_object();
    auto *dialog_value = obj.if_contains("dialog_id");
    bool should_inherit_dialog =
        !dialog_id.empty() &&
        (!dialog_value ||
         (dialog_value->is_string() && dialog_value->as_string().empty()));
    if (should_inherit_dialog) {
        obj["dialog_id"] = dialog_id;
        LOG(INFO) << "继承会话:" << dialog_id;
    } else if (!dialog_value) {
        obj.emplace("dialog_id", dialog_id);
    }

    session_config_snapshot_ = session_jv;
    has_session_config_snapshot_ = true;
    restart_interrup_speaker_fuc_ = interrup_speaker_fuc;
    interrup_speaker_fuc_ = std::move(interrup_speaker_fuc);

    boost::uuids::random_generator gen;
    boost::uuids::uuid u = gen();
    session_id = boost::uuids::to_string(u);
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
    start_session_packet.option.session_id.assign(session_id.begin(),
                                                  session_id.end());
    start_session_packet.option.session_id_size =
        static_cast<uint32_t>(start_session_packet.option.session_id.size());
    std::string json_str = boost::json::serialize(session_jv);
    start_session_packet.payload.assign(json_str.begin(), json_str.end());
    start_session_packet.payload_size =
        static_cast<uint32_t>(start_session_packet.payload.size());
    std::vector<uint8_t> bytes = start_session_packet.toBinary();
    if (send_sync_)
        send_sync_(bytes);
}

void DoubaoEventProcessor::FinishSession()
{
    interrup_speaker_fuc_ = nullptr;
    DoubaoBinaryPacket finish_session_packet = {
        .header = { .ProtocolVersion = 0b0001,
                    .HeaderSize = 0b0001,
                    .MessageType = 0b0001,
                    .MessageTypeSpecificFlags = 0b0100,
                    .SerializationMethod = 0b0001,
                    .CompressionMethod = 0b0000,
                    .Reserved = 0 },
        .option = {
            .event = 102,
        },
        .payload_size = 2,
        .payload = { '{', '}' }
    };
    finish_session_packet.option.session_id.assign(session_id.begin(),
                                                   session_id.end());
    finish_session_packet.option.session_id_size =
        static_cast<uint32_t>(finish_session_packet.option.session_id.size());
    std::vector<uint8_t> bytes = finish_session_packet.toBinary();
    if (send_sync_)
        send_sync_(bytes);
}

void DoubaoEventProcessor::SayHello(std::string hello)
{
    if (!session_started_)
        return;
    DoubaoBinaryPacket say_hello_packet = {
        .header = { .ProtocolVersion = 0b0001,
                    .HeaderSize = 0b0001,
                    .MessageType = 0b0001,
                    .MessageTypeSpecificFlags = 0b0100,
                    .SerializationMethod = 0b0001,
                    .CompressionMethod = 0b0000,
                    .Reserved = 0 },
        .option = {
            .event = 300,
        },
        .payload_size = 0,
        .payload = {}
    };
    say_hello_packet.option.session_id.assign(session_id.begin(),
                                              session_id.end());
    say_hello_packet.option.session_id_size =
        static_cast<uint32_t>(say_hello_packet.option.session_id.size());
    boost::json::value jv = { { "content", hello } };
    std::string json = boost::json::serialize(jv);
    say_hello_packet.payload.assign(json.begin(), json.end());
    say_hello_packet.payload_size =
        static_cast<uint32_t>(say_hello_packet.payload.size());
    std::vector<uint8_t> bytes = say_hello_packet.toBinary();
    if (send_sync_)
        send_sync_(bytes);
}

void DoubaoEventProcessor::TaskRequest(int16_t *data, size_t size)
{
    if (!session_started_)
        return;
    DoubaoBinaryPacket task_request_packet = {
        .header = { .ProtocolVersion = 0b0001,
                    .HeaderSize = 0b0001,
                    .MessageType = 0b0010,
                    .MessageTypeSpecificFlags = 0b0100,
                    .SerializationMethod = 0b0000,
                    .CompressionMethod = 0b0000,
                    .Reserved = 0 },
        .option = {
            .event = 200,
        },
        .payload_size = 0,
        .payload = {}
    };
    task_request_packet.option.session_id.assign(session_id.begin(),
                                                 session_id.end());
    task_request_packet.option.session_id_size =
        static_cast<uint32_t>(task_request_packet.option.session_id.size());
    uint8_t *byte_ptr = reinterpret_cast<uint8_t *>(data);
    task_request_packet.payload.assign(byte_ptr,
                                       byte_ptr + (size * sizeof(int16_t)));
    std::vector<uint8_t> bytes = task_request_packet.toBinary();
    if (send_async_)
        send_async_(std::move(bytes));
}

void DoubaoEventProcessor::ChatTTSText(bool start, bool end, std::string str)
{
    if (!session_started_)
        return;
    DoubaoBinaryPacket chat_tts_packet = {
        .header = { .ProtocolVersion = 0b0001,
                    .HeaderSize = 0b0001,
                    .MessageType = 0b0001,
                    .MessageTypeSpecificFlags = 0b0100,
                    .SerializationMethod = 0b0000,
                    .CompressionMethod = 0b0000,
                    .Reserved = 0 },
        .option = {
            .event = 500,
        },
        .payload_size = 0,
        .payload = {}
    };
    chat_tts_packet.option.session_id.assign(session_id.begin(),
                                             session_id.end());
    chat_tts_packet.option.session_id_size =
        static_cast<uint32_t>(chat_tts_packet.option.session_id.size());
    boost::json::value jv = { { "start", start },
                              { "content", str },
                              { "end", end } };
    std::string json = boost::json::serialize(jv);
    chat_tts_packet.payload.assign(json.begin(), json.end());
    chat_tts_packet.payload_size =
        static_cast<uint32_t>(chat_tts_packet.payload.size());
    std::vector<uint8_t> bytes = chat_tts_packet.toBinary();
    if (send_sync_)
        send_sync_(bytes);
}

void DoubaoEventProcessor::ChatTextQuery(std::string str)
{
    if (!session_started_)
        return;
    DoubaoBinaryPacket chat_tts_packet = {
        .header = { .ProtocolVersion = 0b0001,
                    .HeaderSize = 0b0001,
                    .MessageType = 0b0001,
                    .MessageTypeSpecificFlags = 0b0100,
                    .SerializationMethod = 0b0000,
                    .CompressionMethod = 0b0000,
                    .Reserved = 0 },
        .option = {
            .event = 501,
        },
        .payload_size = 0,
        .payload = {}
    };
    chat_tts_packet.option.session_id.assign(session_id.begin(),
                                             session_id.end());
    chat_tts_packet.option.session_id_size =
        static_cast<uint32_t>(chat_tts_packet.option.session_id.size());
    boost::json::value jv = { { "content", str } };
    std::string json = boost::json::serialize(jv);
    chat_tts_packet.payload.assign(json.begin(), json.end());
    chat_tts_packet.payload_size =
        static_cast<uint32_t>(chat_tts_packet.payload.size());
    std::vector<uint8_t> bytes = chat_tts_packet.toBinary();
    if (send_sync_)
        send_sync_(bytes);
}

void DoubaoEventProcessor::ChatRAGText(std::string str)
{
    if (!session_started_)
        return;
    DoubaoBinaryPacket chat_rag_packet = {
        .header = { .ProtocolVersion = 0b0001,
                    .HeaderSize = 0b0001,
                    .MessageType = 0b0001,
                    .MessageTypeSpecificFlags = 0b0100,
                    .SerializationMethod = 0b0000,
                    .CompressionMethod = 0b0000,
                    .Reserved = 0 },
        .option = {
            .event = 502,
        },
        .payload_size = 0,
        .payload = {}
    };
    chat_rag_packet.option.session_id.assign(session_id.begin(),
                                             session_id.end());
    chat_rag_packet.option.session_id_size =
        static_cast<uint32_t>(chat_rag_packet.option.session_id.size());
    boost::json::value jv = { { "external_rag", str } };
    std::string json = boost::json::serialize(jv);
    chat_rag_packet.payload.assign(json.begin(), json.end());
    chat_rag_packet.payload_size =
        static_cast<uint32_t>(chat_rag_packet.payload.size());
    std::vector<uint8_t> bytes = chat_rag_packet.toBinary();
    if (send_sync_)
        send_sync_(bytes);
}

} // namespace konodoki
