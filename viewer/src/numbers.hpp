#pragma once

#include <cmath>
#include <cstdint>

namespace callsign::viewer {

// «Не число» и бесконечность это ошибка ядра, её должно быть видно. Поэтому у них свои знаки,
// battle.js превращает их обратно. Разница любых двух знаков ещё точна в числах JavaScript.
inline constexpr std::int64_t not_a_number = 2'000'000'000'000'000;
inline constexpr std::int64_t infinite = 3'000'000'000'000'000;
inline constexpr std::int64_t missing = 4'000'000'000'000'000;  // боец этого не знает

inline std::int64_t rounded(float value, double scale) {
    const double scaled = static_cast<double>(value) * scale;
    if (std::isnan(scaled)) return not_a_number;
    if (std::isinf(scaled)) return scaled > 0 ? infinite : -infinite;
    if (scaled > 1e15) return 1'000'000'000'000'000;
    if (scaled < -1e15) return -1'000'000'000'000'000;
    return std::llround(scaled);
}
inline std::int64_t centimeters(float meters) { return rounded(meters, 100.0); }
inline std::int64_t percent(float share) { return rounded(share, 100.0); }
inline std::int64_t degrees(float radians) { return rounded(radians, 57.29577951308232); }

}  // namespace callsign::viewer
