#pragma once

#include <algorithm>
#include <cmath>
#include <numbers>

namespace callsign {

// Формулы, общие для частей ядра. Части подключают этот файл только в своих src.

inline constexpr float pi = std::numbers::pi_v<float>;
inline constexpr float gravity_mps2 = 9.80665f;

inline float unit(float value) { return std::clamp(value, 0.0f, 1.0f); }

// Во сколько раз черта меняет величину: 1 при средней черте, spread при 1, 1/spread при 0.
inline float factor(float trait, float spread) { return std::pow(spread, 2.0f * unit(trait) - 1.0f); }


// Взгляд человека на дело. Единственное место, где черты, опыт и состояние складываются для решений командира и бойца.
struct Outlook {
    float daring = 0.5f;  // 0 видит опасность, 1 видит шанс
    float grasp = 0.5f;   // 0 знает только очевидное, 1 знает все приёмы
    float duty = 0.5f;    // 0 думает о себе, 1 о приказе и своём месте. Держится на дисциплине и на вере в командира
};

inline Outlook outlook(const Character& c, const FighterState& s) {
    const float clear = 1.0f - unit(std::max({s.fear, s.suppression, s.fatigue}));
    return {(unit(c.initiative) + unit(c.composure) + 1.0f - unit(c.care)) / 3.0f * (1.0f - unit(s.fear)), unit(s.experience) * clear, 0.5f * (unit(c.discipline) + unit(s.trust_in_commander)) * (1.0f - unit(s.fear))};
}

}  // namespace callsign
