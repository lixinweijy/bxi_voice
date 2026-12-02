#include "TemperatureAlarmSchedule.hpp"

#include <cassert>
#include <limits>

int main()
{
    using namespace std::chrono_literals;
    using konodoki::TemperatureAlarmSchedule;
    using konodoki::temperature_alarm_interval;
    assert(temperature_alarm_interval(59.9) == 0s);
    assert(temperature_alarm_interval(60.0) == 0s);
    assert(temperature_alarm_interval(60.1) == 20s);
    assert(temperature_alarm_interval(70.0) == 20s);
    assert(temperature_alarm_interval(70.1) == 10s);
    assert(temperature_alarm_interval(80.0) == 10s);
    assert(temperature_alarm_interval(80.1) == 5s);
    assert(temperature_alarm_interval(100) == 5s);
    assert(temperature_alarm_interval(std::numeric_limits<double>::quiet_NaN()) == 0s);
    assert(temperature_alarm_interval(std::numeric_limits<double>::infinity()) == 0s);
    assert(temperature_alarm_interval(64, 65) == 0s);
    const auto start = TemperatureAlarmSchedule::Clock::time_point{};
    for (double temperature : {65.0, 75.0, 85.0}) {
        TemperatureAlarmSchedule alarm;
        const auto interval = temperature_alarm_interval(temperature);
        for (int second = 0; second <= 60; ++second)
            assert(alarm.due(temperature, start + std::chrono::seconds(second)) ==
                   (second % interval.count() == 0));
    }
    TemperatureAlarmSchedule alarm;
    assert(alarm.due(65, start));
    assert(!alarm.due(75, start + 9s));
    assert(alarm.due(75, start + 10s));
    assert(!alarm.due(85, start + 14s));
    assert(alarm.due(85, start + 15s));
    assert(!alarm.due(65, start + 25s));
    assert(alarm.due(65, start + 35s));
    assert(!alarm.due(60, start + 36s));
    assert(alarm.due(85, start + 37s));
    assert(!alarm.due(85, start + 37499ms));
    assert(alarm.due(85, start + 42s));
}
