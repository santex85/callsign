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

// Два независимых признака одного и того же, каждый от 0 до 1, где 0.5 это «не знаю». Вместе убеждают сильнее (формула Байеса).
inline float together(float a, float b) {
    const float yes = a * b, no = (1.0f - a) * (1.0f - b);
    return yes + no > 0.0f ? yes / (yes + no) : 0.5f;
}

}  // namespace callsign
