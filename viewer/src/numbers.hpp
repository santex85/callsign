#pragma once

#include <cmath>
#include <cstdint>

namespace callsign::viewer {

// Округление без сюрпризов: бесконечность и «не число» в целое превращать нельзя.
inline std::int64_t rounded(float value, double scale) {
    const double scaled = static_cast<double>(value) * scale;
    if (std::isnan(scaled)) return 0;
    if (scaled > 1e15) return 1'000'000'000'000'000;
    if (scaled < -1e15) return -1'000'000'000'000'000;
    return std::llround(scaled);
}
inline std::int64_t centimeters(float meters) { return rounded(meters, 100.0); }
inline std::int64_t percent(float share) { return rounded(share, 100.0); }
inline std::int64_t degrees(float radians) { return rounded(radians, 57.29577951308232); }

}  // namespace callsign::viewer
