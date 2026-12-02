#include "CpuTemperatureMonitor.hpp"

#include <cassert>
#include <filesystem>
#include <fstream>
#include <string>
#include <unistd.h>

int main()
{
    namespace fs = std::filesystem;
    const auto root = fs::temp_directory_path() /
        ("bxi-temperature-test-" + std::to_string(getpid()));
    fs::create_directories(root);
    auto add = [&](int index, char const *type, char const *temperature) {
        const auto zone = root / ("thermal_zone" + std::to_string(index));
        fs::create_directory(zone);
        std::ofstream(zone / "type") << type;
        std::ofstream(zone / "temp") << temperature;
    };
    assert(!konodoki::read_cpu_temperature(root));
    add(0, "soc-thermal", "42500");
    add(1, "bigcore0-thermal", "49750");
    add(2, "iwlwifi_1", "95000");
    add(3, "gpu-thermal", "85000");
    add(4, "littlecore-thermal", "invalid");
    assert(konodoki::read_cpu_temperature(root) == 49.75);
    fs::remove_all(root);
    assert(!konodoki::read_cpu_temperature(root));
}
