#pragma once

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <optional>
#include <string>

namespace konodoki {

inline std::optional<double> read_cpu_temperature(
    std::filesystem::path const &root = "/sys/class/thermal")
{
    std::optional<double> maximum;
    std::error_code error;
    std::filesystem::directory_iterator zone(root, error), end;
    for (; !error && zone != end; zone.increment(error)) {
        if (zone->path().filename().string().find("thermal_zone") != 0)
            continue;
        std::string type;
        std::ifstream(zone->path() / "type") >> type;
        const bool cpu_sensor = type == "soc-thermal" ||
            type.find("cpu") != std::string::npos ||
            type.find("bigcore") != std::string::npos ||
            type.find("littlecore") != std::string::npos;
        if (!cpu_sensor)
            continue;
        double millidegrees;
        if (!(std::ifstream(zone->path() / "temp") >> millidegrees) ||
            !std::isfinite(millidegrees))
            continue;
        const double degrees = millidegrees / 1000.0;
        maximum = maximum ? std::max(*maximum, degrees) : degrees;
    }
    return maximum;
}

} // namespace konodoki
