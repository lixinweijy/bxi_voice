#include "voice_dialog/backends/doubao/DoubaoSession.hpp"

namespace konodoki
{

namespace
{
constexpr size_t kMaxReconnectCachedAudioSamples = 16000 * 30;
}

DoubaoSession::DoubaoSession(boost::json::value &config_jv,
                             DoubaoSessionOptions opts)
    : config_(read_doubao_config(config_jv))
    , transport_(config_.websocket)
    , tts_cb_(std::move(opts.on_tts))
    , custom_reply_(std::move(opts.on_custom_reply))
    , response_cb_(std::move(opts.on_response))
    , hello_text_(std::move(opts.hello_text))
{
    transport_.set_packet_handler([this](DoubaoBinaryPacket p) {
        handle_incoming_packet(std::move(p));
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

std::string DoubaoSession::usage_report() const
{
    std::stringstream ss;
    ss << std::endl
       << "[消耗统计]" << std::endl
       << "输入: 文本(" << in_text_token_sum_ << ") 音频("
       << in_audio_token_sum_ << ")" << std::endl
       << "输出: 文本(" << out_text_token_sum_ << ") 音频("
       << out_audio_token_sum_ << ")" << std::endl
       << "总共消耗Tokens:"
       << in_text_token_sum_ + in_audio_token_sum_ + out_text_token_sum_ +
              out_audio_token_sum_
       << std::endl;
    ss << "缓存命中: " << cached_text_token_sum_;
    return ss.str();
}

void DoubaoSession::begin_backend_connection()
{
    start_connection();
}

void DoubaoSession::end_backend_connection()
{
    finish_connection();
}

void DoubaoSession::begin_conversation(
    boost::json::value &session_config,
    std::function<void()> on_user_barge_in)
{
    start_session(session_config, std::move(on_user_barge_in));
}

void DoubaoSession::end_conversation()
{
    finish_session();
}

void DoubaoSession::send_greeting(std::string text)
{
    send_hello(std::move(text));
}

void DoubaoSession::send_microphone_frame(int16_t *pcm, size_t sample_count)
{
    if (reconnecting_after_wake_.load() || transport_.is_reconnecting() ||
        !transport_.is_connected()) {
        cache_microphone_frame(pcm, sample_count);
        return;
    }

    send_task_audio(pcm, sample_count);
}

void DoubaoSession::push_tts_text(bool first_chunk, bool last_chunk,
                                  std::string text)
{
    send_tts_text(first_chunk, last_chunk, std::move(text));
}

void DoubaoSession::push_text_query(std::string text)
{
    send_text_query(std::move(text));
}

void DoubaoSession::push_external_context(std::string context_text)
{
    send_external_context(std::move(context_text));
}

void DoubaoSession::notify_drop_current_tts_sentence()
{
    drop_current_tts_sentence();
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
                    restart_connection_and_session();
                    flush_cached_microphone_frames();
                }
                reconnecting_after_wake_.store(false);

                if (transport_.is_connected()) {
                    send_text_query(std::move(keyword));
                }
            });
        return;
    }

    send_text_query(std::move(keyword));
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
                send_task_audio(frame.data(), frame.size());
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

} // namespace konodoki
