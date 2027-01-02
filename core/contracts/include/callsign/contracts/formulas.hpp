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

}  // namespace callsign
