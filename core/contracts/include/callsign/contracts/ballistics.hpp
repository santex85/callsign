#pragma once

#include <cstdint>
#include <optional>
#include <vector>

#include "callsign/contracts/event.hpp"

namespace callsign {

// Выстрел, бросок или пуск. Полёт и разброс считает баллистика, одинаково для всех.
struct Launch {
    std::optional<FighterId> shooter;  // пусто: прилетело из-за края карты
    WeaponId weapon;
    Vec3 muzzle;
    Vec3 aim_point;
    float aim_error_rad = 0.0f;
};

struct Projectile {
    std::uint64_t id = 0;
    std::optional<FighterId> shooter;
    WeaponId weapon;
    Vec3 position;
    Vec3 velocity;
    float age_s = 0.0f;
    std::optional<float> fuze_s;  // возраст, в котором взорвётся. Выбирается один раз, при броске
};

struct Projectiles {
    std::vector<Projectile> flying;
    std::uint64_t next_id = 0;
};

}  // namespace callsign
