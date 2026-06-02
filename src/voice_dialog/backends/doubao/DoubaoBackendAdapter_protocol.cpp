#include "DoubaoBackendAdapter.hpp"

#include "DoubaoProtocolCodec.hpp"
#include "DoubaoSessionState.hpp"
#include "util/uuid.hpp"

#include <ng-log/logging.h>
#include <sstream>
#include <stdexcept>
#include <unordered_map>

namespace konodoki
{

void DoubaoBackendAdapter::handle_incoming_packet(DoubaoBinaryPacket p)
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

void DoubaoBackendAdapter::dispatch_event(int event_id, const DoubaoBinaryPacket &p)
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
    LOG(WARNING) << "[未处理的事件] ID: " << event_id
                 << " | 名称: " << event_name;
}

void DoubaoBackendAdapter::drop_current_tts_sentence()
{
    state_->sentence_wait += 2;
}

void DoubaoBackendAdapter::handle_error(const DoubaoBinaryPacket &p)
{
    std::string payload(p.payload.begin(), p.payload.end());
    LOG(ERROR) << "[BXI错误] event=" << p.option.event
               << " code=" << p.option.code
               << (payload.empty() ? "" : " payload=") << payload;

    if (!state_->has_turn_config_snapshot) {
        LOG(ERROR) << "[BXI] 没有可用于重启的 session 配置，跳过重启";
        return;
    }
    if (state_->restarting_session) {
        LOG(WARNING) << "[BXI] 会话正在重启，忽略重复错误事件";
        return;
    }

    state_->restarting_session = true;
    try {
        LOG(WARNING) << "[BXI] 发生错误，关闭当前会话后重新启动";

        if (!state_->session_id.empty()) {
            finish_session();
        } else {
            state_->session_started = false;
        }

        state_->reset_response_streams();

        start_session(state_->turn_config_snapshot);
    } catch (const std::exception &e) {
        LOG(ERROR) << "[BXI] session 重启失败: " << e.what();
    }
    state_->restarting_session = false;
}

void DoubaoBackendAdapter::handle_session_started(const DoubaoBinaryPacket &p)
{
    state_->session_started = true;
    try {
        auto dialog_id =
            DoubaoProtocolCodec::decode_session_started_dialog_id(p);
        if (dialog_id) {
            state_->dialog_id = *dialog_id;
            emit_status("[BXI] 会话启动 dialog_id=" + *dialog_id);
        }
    } catch (const std::exception &e) {
        LOG(ERROR) << "异常: " << e.what();
    }
    if (!hello_text_.empty()) {
        send_hello(hello_text_);
    }
}

void DoubaoBackendAdapter::handle_session_finished(const DoubaoBinaryPacket &p)
{
    (void)p;
    emit_status("[BXI] 会话结束 dialog_id=" + state_->dialog_id);
    state_->session_started = false;
}

void DoubaoBackendAdapter::handle_usage_response(const DoubaoBinaryPacket &p)
{
    try {
        auto usage = DoubaoProtocolCodec::decode_usage(p);
        if (!usage) {
            return;
        }
        state_->usage.add(usage->input_text_tokens,
                          usage->input_audio_tokens,
                          usage->output_text_tokens,
                          usage->output_audio_tokens);
        std::ostringstream usage_status;
        usage_status << "[BXI] 消耗统计 输入: 文本("
                     << usage->input_text_tokens << ") 音频("
                     << usage->input_audio_tokens << ") 输出: 文本("
                     << usage->output_text_tokens << ") 音频("
                     << usage->output_audio_tokens << ") 总共消耗Tokens:"
                     << usage->input_text_tokens + usage->input_audio_tokens +
                            usage->output_text_tokens +
                            usage->output_audio_tokens;
        emit_status(usage_status.str());
        if (usage->has_cached_text_tokens) {
            emit_status("[BXI] 缓存命中: " +
                        std::to_string(usage->cached_text_tokens));
            state_->usage.add_cached_text(usage->cached_text_tokens);
        }
    } catch (const std::exception &e) {
        LOG(ERROR) << "Usage 解析失败: " << e.what();
    }
}

void DoubaoBackendAdapter::handle_tts_sentence_start(
    const DoubaoBinaryPacket &p)
{
    if (state_->sentence_wait > 0) {
        state_->sentence_wait--;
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
        auto sentence = DoubaoProtocolCodec::decode_tts_sentence_start(p);
        std::string type_text;
        auto it = type_map.find(sentence.type);
        type_text = (it != type_map.end()) ? it->second :
                                             ("❓ [未知: " + sentence.type + "]");
        std::string is_blocked =
            (state_->sentence_wait == 1) ? "[被用户自定义回复拦截]" : "";

        std::string log_msg =
            "[合成音频开始]" + is_blocked + "\n" + type_text + ": " +
            sentence.text;
        emit_status(log_msg);

    } catch (const std::exception &e) {
        LOG(ERROR) << "解析 JSON 失败: " << e.what() << " | 原始数据: "
                   << std::string(p.payload.begin(), p.payload.end());
    }
}

void DoubaoBackendAdapter::handle_tts_sentence_end(const DoubaoBinaryPacket &p)
{
    (void)p;
    emit_status("[BXI] 合成音频分句结束");
}

void DoubaoBackendAdapter::handle_tts_audio(const DoubaoBinaryPacket &p)
{
    if (state_->sentence_wait <= 0 && event_handler_) {
        event_handler_(voice_dialog::BackendEvent::tts_audio(p.payload));
    }
}

void DoubaoBackendAdapter::handle_asr_info(const DoubaoBinaryPacket &p)
{
    (void)p;
    emit_status("[BXI] 用户开始说话");
    if (event_handler_) {
        event_handler_(voice_dialog::BackendEvent::user_barge_in());
    }
    if (state_->chat_response_stream.str().size() > 0) {
        std::string is_blocked =
            (state_->sentence_wait == 1) ? "[被用户自定义回复拦截]" : "";
        emit_status("[BXI] 模型回复" + is_blocked + ": " +
                    state_->chat_response_stream.str());
        std::stringstream().swap(state_->chat_response_stream);
    }
}

void DoubaoBackendAdapter::handle_asr_response(const DoubaoBinaryPacket &p)
{
    try {
        auto text = DoubaoProtocolCodec::decode_interim_asr_text(p);
        if (text) {
            state_->asr_stream.str(*text);
        }
    } catch (const std::exception &e) {
        LOG(ERROR) << "异常: " << e.what();
    }
}

void DoubaoBackendAdapter::handle_asr_ended(const DoubaoBinaryPacket &p)
{
    (void)p;
    if (event_handler_) {
        event_handler_(voice_dialog::BackendEvent::user_speech_end(
            state_->asr_stream.str()));
    }
    std::stringstream().swap(state_->asr_stream);
}

void DoubaoBackendAdapter::handle_chat_response(const DoubaoBinaryPacket &p)
{
    try {
        auto content = DoubaoProtocolCodec::decode_chat_content(p);
        if (content) {
            state_->chat_response_stream << *content;
        }
    } catch (const std::exception &e) {
        LOG(ERROR) << "异常: " << e.what();
    }
}

void DoubaoBackendAdapter::handle_chat_ended(const DoubaoBinaryPacket &p)
{
    (void)p;
    std::string is_blocked =
        (state_->sentence_wait == 1) ? "[被用户自定义回复拦截]" : "";
    emit_status("[BXI] 模型回复" + is_blocked + ": " +
                state_->chat_response_stream.str());
    if (event_handler_) {
        event_handler_(voice_dialog::BackendEvent::model_response(
            state_->chat_response_stream.str()));
    }
    std::stringstream().swap(state_->chat_response_stream);
}

void DoubaoBackendAdapter::start_connection()
{
    transport_.write_sync(DoubaoProtocolCodec::start_connection().toBinary());
}

void DoubaoBackendAdapter::restart_connection_and_session()
{
    LOG(WARNING) << "[BXI] WebSocket 已重连，重新握手并恢复会话";

    state_->reset_response_streams();

    start_connection();
    if (!state_->has_turn_config_snapshot) {
        LOG(ERROR) << "[BXI] 没有可用于重启的 session 配置，跳过恢复会话";
        return;
    }

    start_session(state_->turn_config_snapshot);
}

void DoubaoBackendAdapter::finish_connection()
{
    transport_.write_sync(DoubaoProtocolCodec::finish_connection().toBinary());
}

void DoubaoBackendAdapter::start_session(DoubaoTurnConfig const &turn_config)
{
    state_->turn_config_snapshot = turn_config;
    state_->has_turn_config_snapshot = true;

    state_->session_id = random_uuid_string();
    auto payload =
        turn_config.session_template.start_payload(state_->dialog_id);
    transport_.write_sync(
        DoubaoProtocolCodec::start_session(state_->session_id, payload)
            .toBinary());
}

void DoubaoBackendAdapter::finish_session()
{
    transport_.write_sync(
        DoubaoProtocolCodec::finish_session(state_->session_id).toBinary());
}

void DoubaoBackendAdapter::send_hello(std::string hello)
{
    if (!state_->session_started)
        return;
    transport_.write_sync(
        DoubaoProtocolCodec::hello(state_->session_id, hello).toBinary());
}

void DoubaoBackendAdapter::send_task_audio(int16_t *data, size_t size)
{
    if (!state_->session_started)
        return;
    transport_.write_async(
        DoubaoProtocolCodec::audio(state_->session_id, data, size)
            .toBinary());
}

void DoubaoBackendAdapter::send_protocol_tts_text(bool start, bool end, std::string str)
{
    if (!state_->session_started)
        return;
    transport_.write_sync(
        DoubaoProtocolCodec::tts_text(state_->session_id, start, end, str)
            .toBinary());
}

void DoubaoBackendAdapter::send_text_query(std::string str)
{
    if (!state_->session_started)
        return;
    transport_.write_sync(
        DoubaoProtocolCodec::text_query(state_->session_id, str).toBinary());
}

void DoubaoBackendAdapter::send_protocol_external_context(std::string str)
{
    if (!state_->session_started)
        return;
    transport_.write_sync(
        DoubaoProtocolCodec::external_context(state_->session_id, str)
            .toBinary());
}

} // namespace konodoki
