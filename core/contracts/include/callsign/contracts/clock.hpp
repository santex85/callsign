#pragma once

#include <cstdint>

namespace callsign {

using Tick = std::int64_t;

// Время боя. Часы компьютера в ядре не читаем: иначе бой не повторится.
struct Clock {
    Tick tick = 0;
    int ticks_per_second = 20;

    float dt() const { return 1.0f / static_cast<float>(ticks_per_second); }
    double seconds() const { return static_cast<double>(tick) / ticks_per_second; }
};

}  // namespace callsign
