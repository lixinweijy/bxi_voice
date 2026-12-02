#pragma once

#include <chrono>
#include <cmath>
#include <optional>

namespace konodoki {

inline std::chrono::seconds temperature_alarm_interval(
    double temperature, double alarm_threshold_c = 60.0)
{
    using namespace std::chrono_literals;
    if (!std::isfinite(temperature) || temperature <= alarm_threshold_c)
        return 0s;
    if (temperature > 80.0)
        return 5s;
    if (temperature > 70.0)
        return 10s;
    return 20s;
}

class TemperatureAlarmSchedule {
public:
    using Clock = std::chrono::steady_clock;

    bool due(double temperature, Clock::time_point now,
             double alarm_threshold_c = 60.0)
    {
        const auto interval = temperature_alarm_interval(temperature, alarm_threshold_c);
        if (interval.count() == 0) {
            last_alarm_.reset();
            return false;
        }
        if (last_alarm_ && now - *last_alarm_ < interval)
            return false;
        last_alarm_ = now;
        return true;
    }

private:
    std::optional<Clock::time_point> last_alarm_;
};

} // namespace konodoki
