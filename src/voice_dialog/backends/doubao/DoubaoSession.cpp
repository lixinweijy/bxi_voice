#include "voice_dialog/backends/doubao/DoubaoSession.hpp"

namespace konodoki
{

namespace
{
constexpr size_t kMaxReconnectCachedAudioSamples = 16000 * 30;
}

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

DoubaoSession::~DoubaoSession()
{
    join_reconnect_thread();
}

void DoubaoSession::run()
{
    transport_.run();
}

void DoubaoSession::stop()
{
    join_reconnect_thread();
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
    if (reconnecting_after_wake_.load() || transport_.is_reconnecting() ||
        !transport_.is_connected()) {
        cache_microphone_frame(pcm, sample_count);
        return;
    }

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
    if (!transport_.is_connected()) {
        bool expected = false;
        if (!reconnecting_after_wake_.compare_exchange_strong(expected, true)) {
            return;
        }

        std::lock_guard<std::mutex> lock(reconnect_thread_mtx_);
        if (reconnect_thread_.joinable()) {
            reconnect_thread_.join();
        }
        reconnect_thread_ =
            std::thread([this, keyword = std::move(keyword)]() mutable {
                bool const reconnected = transport_.reconnect_if_disconnected();
                if (reconnected) {
                    processor_.RestartConnectionAndSession();
                    flush_cached_microphone_frames();
                }
                reconnecting_after_wake_.store(false);

                if (transport_.is_connected()) {
                    ChatTextQuery(std::move(keyword));
                }
            });
        return;
    }

    ChatTextQuery(std::move(keyword));
}

void DoubaoSession::cache_microphone_frame(int16_t *pcm, size_t sample_count)
{
    if (!pcm || sample_count == 0) {
        return;
    }

    std::vector<int16_t> frame(pcm, pcm + sample_count);
    std::lock_guard<std::mutex> lock(cached_audio_mtx_);
    cached_audio_samples_ += frame.size();
    cached_audio_frames_.push_back(std::move(frame));

    while (cached_audio_samples_ > kMaxReconnectCachedAudioSamples &&
           !cached_audio_frames_.empty()) {
        cached_audio_samples_ -= cached_audio_frames_.front().size();
        cached_audio_frames_.pop_front();
    }
}

void DoubaoSession::flush_cached_microphone_frames()
{
    while (true) {
        std::deque<std::vector<int16_t>> frames;
        {
            std::lock_guard<std::mutex> lock(cached_audio_mtx_);
            if (cached_audio_frames_.empty()) {
                cached_audio_samples_ = 0;
                return;
            }
            frames.swap(cached_audio_frames_);
            cached_audio_samples_ = 0;
        }

        for (auto &frame : frames) {
            if (!frame.empty()) {
                TaskRequest(frame.data(), frame.size());
            }
        }
    }
}

void DoubaoSession::join_reconnect_thread()
{
    std::lock_guard<std::mutex> lock(reconnect_thread_mtx_);
    if (reconnect_thread_.joinable()) {
        reconnect_thread_.join();
    }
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
