#pragma once

#include <boost/beast/core.hpp>
#include <boost/endian/conversion.hpp>
#include <cstdint>
#include <iomanip>
#include <sstream>
#include <string>
#include <unordered_map>
#include <vector>

namespace konodoki
{

inline std::string bytesToHex(const std::vector<uint8_t> &bytes,
                              int max_len = -1)
{
    if (bytes.empty())
        return "None";
    std::stringstream ss;
    int cnt = 0;
    for (auto b : bytes) {
        ss << std::hex << std::setw(2) << std::setfill('0') << (int)b << " ";
        if (cnt++ > max_len && max_len != -1) {
            break;
        }
    }
    return ss.str();
}

extern const std::unordered_map<int, std::string> DOUBAO_EVENT_MAP;

struct DoubaoBinaryPacket_Header {
    int8_t ProtocolVersion;
    int8_t HeaderSize;
    int8_t MessageType;
    int8_t MessageTypeSpecificFlags;
    int8_t SerializationMethod;
    int8_t CompressionMethod;
    int8_t Reserved;

    std::string toString() const
    {
        std::stringstream ss;
        ss << "[DoubaoHeader] "
           << std::endl
           << "Ver: " << (int)ProtocolVersion << ", "
           << "HeaderSize: " << (int)HeaderSize << ", "
           << "Type: " << (int)MessageType << ", "
           << "SpecificFlags: " << (int)MessageTypeSpecificFlags << ", "
           << "Serial: " << (SerializationMethod == 1 ? "JSON" : "Binary")
           << ", "
           << "Compress: " << (CompressionMethod == 1 ? "Gzip" : "None");
        return ss.str();
    }

    std::string toHex() const
    {
        auto bytes = toBinary();
        std::stringstream ss;
        for (auto b : bytes) {
            ss << std::hex << std::setw(2) << std::setfill('0') << (int)b
               << " ";
        }
        std::string res = ss.str();
        if (!res.empty())
            res.pop_back();
        return res;
    }

    std::vector<uint8_t> toBinary() const
    {
        std::vector<uint8_t> data(4);
        data[0] =
            static_cast<uint8_t>((ProtocolVersion << 4) | (HeaderSize & 0x0F));
        data[1] = static_cast<uint8_t>((static_cast<int8_t>(MessageType) << 4) |
                                       (MessageTypeSpecificFlags & 0x0F));
        data[2] = static_cast<uint8_t>((SerializationMethod << 4) |
                                       (CompressionMethod & 0x0F));
        data[3] = static_cast<uint8_t>(Reserved);
        return data;
    }
};

struct DoubaoBinaryPacket_Option {
    int32_t code{};
    int32_t sequence{};
    int32_t event{};
    uint32_t connect_id_size{};
    std::vector<uint8_t> connect_id;
    uint32_t session_id_size{};
    std::vector<uint8_t> session_id;

    std::vector<uint8_t> toBinary(int8_t MessageTypeSpecificFlags) const
    {
        std::vector<uint8_t> data;
        auto push_be32 = [&](int32_t val) {
            uint32_t be =
                boost::endian::native_to_big(static_cast<uint32_t>(val));
            const uint8_t *p = reinterpret_cast<const uint8_t *>(&be);
            data.insert(data.end(), p, p + 4);
        };
        if (MessageTypeSpecificFlags == 0x0F) {
            push_be32(code);
        } else if (MessageTypeSpecificFlags >= 0x01 &&
                   MessageTypeSpecificFlags <= 0x03) {
            push_be32(sequence);
        } else if (MessageTypeSpecificFlags == 0x04) {
            push_be32(event);
        }

        if (connect_id_size > 0) {
            push_be32(static_cast<uint32_t>(connect_id.size()));
            data.insert(data.end(), connect_id.begin(), connect_id.end());
        } else if (session_id_size > 0) {
            push_be32(static_cast<uint32_t>(session_id.size()));
            data.insert(data.end(), session_id.begin(), session_id.end());
        }

        return data;
    }

    std::string toHex(int8_t MessageTypeSpecificFlags) const
    {
        auto bytes = toBinary(MessageTypeSpecificFlags);
        std::stringstream ss;
        for (auto b : bytes) {
            ss << std::hex << std::setw(2) << std::setfill('0') << (int)b
               << " ";
        }
        std::string res = ss.str();
        if (!res.empty())
            res.pop_back();
        return res;
    }

    std::string toString() const
    {
        std::stringstream ss;
        ss << "[Option] " << std::endl
           << "Code: " << code << ", "
           << "Seq: " << sequence << ", "
           << "Event: " << event << "\n"
           << "ConnectID(" << connect_id.size()
           << "): " << bytesToHex(connect_id) << "\n"
           << "SessionID(" << session_id.size()
           << "): " << bytesToHex(session_id);
        return ss.str();
    }
};

struct DoubaoBinaryPacket {
    DoubaoBinaryPacket_Header header;
    DoubaoBinaryPacket_Option option;
    uint32_t payload_size{};
    std::vector<uint8_t> payload;

    std::string toHex() const
    {
        auto bytes = toBinary();
        std::stringstream ss;
        for (auto b : bytes) {
            ss << std::hex << std::setw(2) << std::setfill('0') << (int)b
               << " ";
        }
        std::string res = ss.str();
        if (!res.empty())
            res.pop_back();
        return res;
    }

    std::vector<uint8_t> toBinary() const
    {
        std::vector<uint8_t> full_packet;
        std::vector<uint8_t> header_bin = header.toBinary();
        full_packet.insert(full_packet.end(), header_bin.begin(),
                           header_bin.end());
        std::vector<uint8_t> option_bin =
            option.toBinary(header.MessageTypeSpecificFlags);
        full_packet.insert(full_packet.end(), option_bin.begin(),
                           option_bin.end());
        uint32_t actual_payload_size = static_cast<uint32_t>(payload.size());
        uint32_t size_be = boost::endian::native_to_big(actual_payload_size);
        const uint8_t *size_ptr = reinterpret_cast<const uint8_t *>(&size_be);
        full_packet.insert(full_packet.end(), size_ptr, size_ptr + 4);
        if (!payload.empty()) {
            full_packet.insert(full_packet.end(), payload.begin(),
                               payload.end());
        }
        return full_packet;
    }

    std::string toString() const
    {
        std::stringstream ss;
        ss << header.toString() << std::endl;
        ss << option.toString() << std::endl;
        ss << "Payload(" << payload_size << ")：" << bytesToHex(payload, 25)
           << std::endl;
        return ss.str();
    }

    bool isError() const
    {
        return header.MessageType == 0x0F ||
               header.MessageTypeSpecificFlags == 0x0F;
    }
};

DoubaoBinaryPacket parse_doubao_packet(boost::beast::flat_buffer &data);

} // namespace konodoki
