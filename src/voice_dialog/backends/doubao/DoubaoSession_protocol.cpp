#include "voice_dialog/backends/doubao/DoubaoSession.hpp"

#include "boost/json/serialize.hpp"
#include <boost/uuid/uuid_generators.hpp>
#include <boost/uuid/uuid_io.hpp>
#include <iostream>
#include <ng-log/logging.h>
#include <stdexcept>
#include <unordered_map>

namespace konodoki
{

void DoubaoSession::handle_incoming_packet(DoubaoBinaryPacket p)
{
    if (p.header.MessageType == 15) {
        handle_error(p);
        return;
    }
    if (p.header.MessageTypeSpecificFlags != 4) {
        return;
    }
    int event_id = p.option.event;
    dispatch_event(event_id, p);
}

void DoubaoSession::dispatch_event(int event_id, const DoubaoBinaryPacket &p)
{
    switch (event_id) {
    case 15:
    case 51:
    case 153:
    case 599:
        handle_error(p);
        return;
    case 150:
        handle_session_started(p);
        return;
    case 152:
        handle_session_finished(p);
        return;
    case 154:
        handle_usage_response(p);
        return;
    case 350:
        handle_tts_sentence_start(p);
        return;
    case 351:
        handle_tts_sentence_end(p);
        return;
    case 352:
        handle_tts_audio(p);
        return;
    case 450:
        handle_asr_info(p);
        return;
    case 451:
        handle_asr_response(p);
        return;
    case 459:
        handle_asr_ended(p);
        return;
    case 550:
        handle_chat_response(p);
        return;
    case 559:
        handle_chat_ended(p);
        return;
    default:
        break;
    }

    auto it_name = DOUBAO_EVENT_MAP.find(event_id);
    std::string event_name =
        (it_name != DOUBAO_EVENT_MAP.end()) ? it_name->second : "未知事件";
    LOG(WARNING)
        << std::endl
        << "[未处理的事件] ID: " << event_id << " | 名称: " << event_name;
}

void DoubaoSession::drop_current_tts_sentence()
{
    sentence_wait_ += 2;
}

void DoubaoSession::handle_error(const DoubaoBinaryPacket &p)
{
    std::string payload(p.payload.begin(), p.payload.end());
    LOG(ERROR) << "[豆包错误] event=" << p.option.event
               << " code=" << p.option.code
               << (payload.empty() ? "" : " payload=") << payload;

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
        LOG(WARNING) << "[豆包] 发生错误，关闭当前会话后重新启动";

        boost::json::value restart_config = session_config_snapshot_;
        auto restart_on_user_barge_in = restart_on_user_barge_in_;

        if (!session_id_.empty()) {
            finish_session();
        } else {
            session_started_ = false;
        }

        std::stringstream().swap(asr_stream_);
        std::stringstream().swap(chat_response_stream_);
        sentence_wait_ = 0;

        start_session(restart_config, std::move(restart_on_user_barge_in));
    } catch (const std::exception &e) {
        LOG(ERROR) << "[豆包] session 重启失败: " << e.what();
    }
    restarting_session_ = false;
}

void DoubaoSession::handle_session_started(const DoubaoBinaryPacket &p)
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
                dialog_id_ = sid;
        std::cout << "[会话启动]" << std::endl
                  << "Dialog_id ID: " << sid << std::endl;
            }
        }
    } catch (const std::exception &e) {
        LOG(ERROR) << "异常: " << e.what() << std::endl;
    }
    if (!hello_text_.empty()) {
        send_hello(hello_text_);
    }
}

void DoubaoSession::handle_session_finished(const DoubaoBinaryPacket &p)
{
    (void)p;
    std::cout << "[会话结束]" << std::endl
              << "Dialog_id ID: " << dialog_id_ << std::endl;
    session_started_ = false;
}

void DoubaoSession::handle_usage_response(const DoubaoBinaryPacket &p)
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
            in_text_token_sum_ += in_text;
            in_audio_token_sum_ += in_audio;
            out_text_token_sum_ += out_text;
            out_audio_token_sum_ += out_audio;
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
                std::cout << "缓存命中: " << cache << std::endl;
                cached_text_token_sum_ += cache;
            }
        }
    } catch (const std::exception &e) {
        LOG(ERROR) << "Usage 解析失败: " << e.what();
    }
}

void DoubaoSession::handle_tts_sentence_start(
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
        std::cout << "\n" << log_msg << std::endl;

    } catch (const std::exception &e) {
        LOG(ERROR) << "解析 JSON 失败: " << e.what() << " | 原始数据: "
                   << std::string(p.payload.begin(), p.payload.end());
    }
}

void DoubaoSession::handle_tts_sentence_end(const DoubaoBinaryPacket &p)
{
    (void)p;
    std::cout << "[合成音频分句结束]" << std::endl;
}

void DoubaoSession::handle_tts_audio(const DoubaoBinaryPacket &p)
{
    if (sentence_wait_ <= 0 && tts_cb_) {
        tts_cb_(p.payload);
    }
}

void DoubaoSession::handle_asr_info(const DoubaoBinaryPacket &p)
{
    (void)p;
    std::cout << "[用户开始说话]" << std::endl;
    if (on_user_barge_in_ != nullptr) {
        on_user_barge_in_();
    }
    if (chat_response_stream_.str().size() > 0) {
        std::string is_blocked =
            (sentence_wait_ == 1) ? "[被用户自定义回复拦截]" : "";
        std::cout << "\n"
                  << "[模型回复]" << is_blocked << std::endl
                  << chat_response_stream_.str() << std::endl;
        std::stringstream().swap(chat_response_stream_);
    }
}

void DoubaoSession::handle_asr_response(const DoubaoBinaryPacket &p)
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
                            asr_stream_.str(text);
                        }
                    }
                }
            }
        }
    } catch (const std::exception &e) {
        LOG(ERROR) << "异常: " << e.what() << std::endl;
    }
}

void DoubaoSession::handle_asr_ended(const DoubaoBinaryPacket &p)
{
    (void)p;
    if (custom_reply_) {
        custom_reply_(asr_stream_.str());
    }
    std::stringstream().swap(asr_stream_);
}

void DoubaoSession::handle_chat_response(const DoubaoBinaryPacket &p)
{
    try {
        std::string json_str(p.payload.begin(), p.payload.end());
        boost::json::value jv = boost::json::parse(json_str);
        if (jv.is_object()) {
            auto const &obj = jv.as_object();
            if (obj.contains("content")) {
                std::string content =
                    boost::json::value_to<std::string>(obj.at("content"));
                chat_response_stream_ << content;
            }
        }
    } catch (const std::exception &e) {
        LOG(ERROR) << "异常: " << e.what() << std::endl;
    }
}

void DoubaoSession::handle_chat_ended(const DoubaoBinaryPacket &p)
{
    (void)p;
    std::string is_blocked =
        (sentence_wait_ == 1) ? "[被用户自定义回复拦截]" : "";
    std::cout << "\n"
              << "[模型回复]" << is_blocked << std::endl
              << chat_response_stream_.str() << std::endl;
    if (response_cb_) {
        response_cb_(chat_response_stream_.str());
    }
    std::stringstream().swap(chat_response_stream_);
}

void DoubaoSession::start_connection()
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
    transport_.write_sync(bytes);
}

void DoubaoSession::restart_connection_and_session()
{
    LOG(WARNING) << "[豆包] WebSocket 已重连，重新握手并恢复会话";

    std::stringstream().swap(asr_stream_);
    std::stringstream().swap(chat_response_stream_);
    sentence_wait_ = 0;

    start_connection();
    if (!has_session_config_snapshot_) {
        LOG(ERROR) << "[豆包] 没有可用于重启的 session 配置，跳过恢复会话";
        return;
    }

    boost::json::value restart_config = session_config_snapshot_;
    start_session(restart_config, restart_on_user_barge_in_);
}

void DoubaoSession::finish_connection()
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
    transport_.write_sync(bytes);
}

void DoubaoSession::start_session(
    boost::json::value &session_jv,
    std::function<void()> on_user_barge_in)
{
    //判断之前是否连接过了dialog，是的话继承上下文
    auto &obj = session_jv.as_object();
    auto *dialog_value = obj.if_contains("dialog_id");
    bool should_inherit_dialog =
        !dialog_id_.empty() &&
        (!dialog_value ||
         (dialog_value->is_string() && dialog_value->as_string().empty()));
    if (should_inherit_dialog) {
        obj["dialog_id"] = dialog_id_;
    } else if (!dialog_value) {
        obj.emplace("dialog_id", dialog_id_);
    }

    session_config_snapshot_ = session_jv;
    has_session_config_snapshot_ = true;
    restart_on_user_barge_in_ = on_user_barge_in;
    on_user_barge_in_ = std::move(on_user_barge_in);

    boost::uuids::random_generator gen;
    boost::uuids::uuid u = gen();
    session_id_ = boost::uuids::to_string(u);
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
    start_session_packet.option.session_id.assign(session_id_.begin(),
                                                  session_id_.end());
    start_session_packet.option.session_id_size =
        static_cast<uint32_t>(start_session_packet.option.session_id.size());
    std::string json_str = boost::json::serialize(session_jv);
    start_session_packet.payload.assign(json_str.begin(), json_str.end());
    start_session_packet.payload_size =
        static_cast<uint32_t>(start_session_packet.payload.size());
    std::vector<uint8_t> bytes = start_session_packet.toBinary();
    transport_.write_sync(bytes);
}

void DoubaoSession::finish_session()
{
    on_user_barge_in_ = nullptr;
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
    finish_session_packet.option.session_id.assign(session_id_.begin(),
                                                   session_id_.end());
    finish_session_packet.option.session_id_size =
        static_cast<uint32_t>(finish_session_packet.option.session_id.size());
    std::vector<uint8_t> bytes = finish_session_packet.toBinary();
    transport_.write_sync(bytes);
}

void DoubaoSession::send_hello(std::string hello)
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
    say_hello_packet.option.session_id.assign(session_id_.begin(),
                                              session_id_.end());
    say_hello_packet.option.session_id_size =
        static_cast<uint32_t>(say_hello_packet.option.session_id.size());
    boost::json::value jv = { { "content", hello } };
    std::string json = boost::json::serialize(jv);
    say_hello_packet.payload.assign(json.begin(), json.end());
    say_hello_packet.payload_size =
        static_cast<uint32_t>(say_hello_packet.payload.size());
    std::vector<uint8_t> bytes = say_hello_packet.toBinary();
    transport_.write_sync(bytes);
}

void DoubaoSession::send_task_audio(int16_t *data, size_t size)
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
    task_request_packet.option.session_id.assign(session_id_.begin(),
                                                 session_id_.end());
    task_request_packet.option.session_id_size =
        static_cast<uint32_t>(task_request_packet.option.session_id.size());
    uint8_t *byte_ptr = reinterpret_cast<uint8_t *>(data);
    task_request_packet.payload.assign(byte_ptr,
                                       byte_ptr + (size * sizeof(int16_t)));
    std::vector<uint8_t> bytes = task_request_packet.toBinary();
    transport_.write_async(std::move(bytes));
}

void DoubaoSession::send_tts_text(bool start, bool end, std::string str)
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
    chat_tts_packet.option.session_id.assign(session_id_.begin(),
                                             session_id_.end());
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
    transport_.write_sync(bytes);
}

void DoubaoSession::send_text_query(std::string str)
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
    chat_tts_packet.option.session_id.assign(session_id_.begin(),
                                             session_id_.end());
    chat_tts_packet.option.session_id_size =
        static_cast<uint32_t>(chat_tts_packet.option.session_id.size());
    boost::json::value jv = { { "content", str } };
    std::string json = boost::json::serialize(jv);
    chat_tts_packet.payload.assign(json.begin(), json.end());
    chat_tts_packet.payload_size =
        static_cast<uint32_t>(chat_tts_packet.payload.size());
    std::vector<uint8_t> bytes = chat_tts_packet.toBinary();
    transport_.write_sync(bytes);
}

void DoubaoSession::send_external_context(std::string str)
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
    chat_rag_packet.option.session_id.assign(session_id_.begin(),
                                             session_id_.end());
    chat_rag_packet.option.session_id_size =
        static_cast<uint32_t>(chat_rag_packet.option.session_id.size());
    boost::json::value jv = { { "external_rag", str } };
    std::string json = boost::json::serialize(jv);
    chat_rag_packet.payload.assign(json.begin(), json.end());
    chat_rag_packet.payload_size =
        static_cast<uint32_t>(chat_rag_packet.payload.size());
    std::vector<uint8_t> bytes = chat_rag_packet.toBinary();
    transport_.write_sync(bytes);
}

} // namespace konodoki
