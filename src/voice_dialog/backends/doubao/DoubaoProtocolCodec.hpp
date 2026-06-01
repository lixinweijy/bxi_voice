#pragma once

#include "doubao_protocol.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace konodoki
{

class DoubaoProtocolCodec {
public:
    struct UsageDelta {
        int64_t input_text_tokens{};
        int64_t input_audio_tokens{};
        int64_t output_text_tokens{};
        int64_t output_audio_tokens{};
        int64_t cached_text_tokens{};
        bool has_cached_text_tokens{};
    };

    struct TtsSentenceStart {
        std::string type;
        std::string text;
    };

    static DoubaoBinaryPacket start_connection();
    static DoubaoBinaryPacket finish_connection();
    static DoubaoBinaryPacket start_session(std::string const &session_id,
                                            std::string const &json_payload);
    static DoubaoBinaryPacket finish_session(std::string const &session_id);
    static DoubaoBinaryPacket hello(std::string const &session_id,
                                    std::string const &text);
    static DoubaoBinaryPacket audio(std::string const &session_id,
                                    int16_t const *pcm,
                                    size_t sample_count);
    static DoubaoBinaryPacket tts_text(std::string const &session_id,
                                       bool start, bool end,
                                       std::string const &text);
    static DoubaoBinaryPacket text_query(std::string const &session_id,
                                         std::string const &text);
    static DoubaoBinaryPacket external_context(std::string const &session_id,
                                               std::string const &text);

    static std::optional<std::string>
    decode_session_started_dialog_id(DoubaoBinaryPacket const &packet);
    static std::optional<UsageDelta>
    decode_usage(DoubaoBinaryPacket const &packet);
    static TtsSentenceStart
    decode_tts_sentence_start(DoubaoBinaryPacket const &packet);
    static std::optional<std::string>
    decode_interim_asr_text(DoubaoBinaryPacket const &packet);
    static std::optional<std::string>
    decode_chat_content(DoubaoBinaryPacket const &packet);

private:
    static DoubaoBinaryPacket command_packet(int event,
                                             int8_t serialization_method = 1);
    static DoubaoBinaryPacket audio_packet(int event);
    static void attach_session_id(DoubaoBinaryPacket &packet,
                                  std::string const &session_id);
    static void attach_json_payload(DoubaoBinaryPacket &packet,
                                    std::string const &json_payload);
};

} // namespace konodoki
