#pragma once

#include <vector>

#include "callsign/contracts/catalog.hpp"

namespace callsign {

// Числа одного оружия, вынутые из таблицы один раз: искать их по имени на каждой пуле дорого.
// Ноль: к этому виду оружия число не относится.
struct Arm {
    WeaponKind kind = WeaponKind::SmallArm;
    float spread_rad = 0.0f;
    float near_miss_m = 0.0f;
    float max_speed_mps = 0.0f;  // у пули это просто скорость

    // пуля
    float shot_audible_m = 0.0f;
    float crack_audible_m = 0.0f;

    // граната и мина
    float elevation_rad = 0.0f;
    float explosion_audible_m = 0.0f;
    float fragment_range_m = 0.0f;
    float fragments = 0.0f;  // сколько опасных осколков летит во все стороны, подобрано под радиус поражения
    float fuze_min_s = 0.0f;
    float fuze_max_s = 0.0f;
    float incoming_s = 0.0f;
    float incoming_audible_m = 0.0f;
};

inline constexpr float gravity_mps2 = 9.80665f;

std::vector<Arm> read_arms(const Catalog& catalog, float casualty_probability);

}  // namespace callsign
