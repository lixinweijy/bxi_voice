#include "voice_dialog/backends/doubao/DoubaoSession.hpp"

namespace konodoki
{

DoubaoSession::DoubaoSession(boost::json::value &config_jv,
                             DoubaoSessionOptions opts)
    : transport_(config_jv)
    , processor_(std::move(opts))
{
    processor_.bind_send(
        [this](const std::vector<uint8_t> &b) { transport_.write_sync(b); },
        [this](std::vector<uint8_t> b) {
            transport_.write_async(std::move(b));
        });
    transport_.set_packet_handler([this](DoubaoBinaryPacket p) {
        processor_.handle_incoming_packet(std::move(p));
    });
}

void DoubaoSession::run()
{
    transport_.run();
}

void DoubaoSession::stop()
{
    transport_.stop();
}

std::string DoubaoSession::getUsage() const
{
    return processor_.getUsage();
}

std::string DoubaoSession::usage_report() const
{
    return getUsage();
}

void DoubaoSession::begin_backend_connection()
{
    StartConnection();
}

void DoubaoSession::end_backend_connection()
{
    FinishConnection();
}

void DoubaoSession::begin_conversation(
    boost::json::value &session_config,
    std::function<void()> on_user_barge_in)
{
    StartSession(session_config, std::move(on_user_barge_in));
}

void DoubaoSession::end_conversation()
{
    FinishSession();
}

void DoubaoSession::send_greeting(std::string text)
{
    SayHello(std::move(text));
}

void DoubaoSession::send_microphone_frame(int16_t *pcm, size_t sample_count)
{
    TaskRequest(pcm, sample_count);
}

void DoubaoSession::push_tts_text(bool first_chunk, bool last_chunk,
                                  std::string text)
{
    ChatTTSText(first_chunk, last_chunk, std::move(text));
}

void DoubaoSession::push_text_query(std::string text)
{
    ChatTextQuery(std::move(text));
}

void DoubaoSession::push_external_context(std::string context_text)
{
    ChatRAGText(std::move(context_text));
}

void DoubaoSession::notify_drop_current_tts_sentence()
{
    LostOneSentence();
}

void DoubaoSession::notify_wake_word_detected(std::string keyword)
{
    (void)keyword;
    ChatTextQuery(std::move(keyword));
}

void DoubaoSession::StartConnection()
{
    processor_.StartConnection();
}

void DoubaoSession::FinishConnection()
{
    processor_.FinishConnection();
}

void DoubaoSession::StartSession(boost::json::value &session_jv,
                                 std::function<void(void)> interrup_speaker_fuc)
{
    processor_.StartSession(session_jv, std::move(interrup_speaker_fuc));
}

void DoubaoSession::FinishSession()
{
    processor_.FinishSession();
}

void DoubaoSession::SayHello(std::string hello)
{
    processor_.SayHello(std::move(hello));
}

void DoubaoSession::TaskRequest(int16_t *data, size_t size)
{
    processor_.TaskRequest(data, size);
}

void DoubaoSession::ChatTTSText(bool start, bool end, std::string str)
{
    processor_.ChatTTSText(start, end, std::move(str));
}

void DoubaoSession::ChatTextQuery(std::string str)
{
    processor_.ChatTextQuery(std::move(str));
}

void DoubaoSession::ChatRAGText(std::string str)
{
    processor_.ChatRAGText(std::move(str));
}

void DoubaoSession::LostOneSentence()
{
    processor_.LostOneSentence();
}

} // namespace konodoki
