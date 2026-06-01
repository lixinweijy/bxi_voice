#pragma once

#include <array>
#include <cstdint>
#include <iomanip>
#include <random>
#include <sstream>
#include <string>

namespace konodoki::voice_dialog
{

inline std::string random_uuid_string()
{
    std::array<uint8_t, 16> bytes{};
    std::random_device rd;
    for (auto &byte : bytes) {
        byte = static_cast<uint8_t>(rd());
    }

    bytes[6] = static_cast<uint8_t>((bytes[6] & 0x0f) | 0x40);
    bytes[8] = static_cast<uint8_t>((bytes[8] & 0x3f) | 0x80);

    std::ostringstream oss;
    oss << std::hex << std::setfill('0');
    for (size_t i = 0; i < bytes.size(); ++i) {
        if (i == 4 || i == 6 || i == 8 || i == 10) {
            oss << '-';
        }
        oss << std::setw(2) << static_cast<int>(bytes[i]);
    }
    return oss.str();
}

} // namespace konodoki::voice_dialog

namespace konodoki
{
using voice_dialog::random_uuid_string;
}
