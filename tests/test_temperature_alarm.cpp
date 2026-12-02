#include "TemperatureAlarmTone.hpp"

#include <cassert>
#include <cmath>
#include <fstream>

int main(int argc, char **argv)
{
    const auto pcm = konodoki::voice_dialog::make_temperature_alarm_tone();
    assert(pcm.size() == 12480); // Three 180 ms tones, two 120 ms gaps at 16 kHz.
    for (auto sample : pcm)
        assert(std::abs(static_cast<int>(sample)) <= 4915);
    for (int beep = 0; beep < 3; ++beep) {
        const int start = beep * 4800;
        assert(pcm[start] == 0 && pcm[start + 2879] == 0);
        double energy = 0, at_1000 = 0, at_500 = 0;
        for (int i = 0; i < 2880; ++i) {
            const double sample = pcm[start + i];
            energy += sample * sample;
            at_1000 += sample * std::sin(6.283185307179586 * 1000 * i / 16000);
            at_500 += sample * std::sin(6.283185307179586 * 500 * i / 16000);
        }
        assert(std::sqrt(energy / 2880) > 3000);
        assert(at_1000 > 20 * std::abs(at_500));
        if (beep < 2)
            for (int i = start + 2880; i < start + 4800; ++i)
                assert(pcm[i] == 0);
    }
    if (argc == 2) {
        std::ofstream output(argv[1], std::ios::binary);
        output.write(reinterpret_cast<char const *>(pcm.data()),
                     pcm.size() * sizeof(pcm[0]));
        assert(output.good());
    }
}
