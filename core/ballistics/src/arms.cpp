#include "arms.hpp"

#include <cmath>
#include <numbers>
#include <stdexcept>
#include <string>

namespace callsign {
namespace {

Arm read_arm(const WeaponType& weapon, const BodyShapes& shapes, float casualty_probability) {
    const auto read = [&](const char* name) {
        if (!weapon.numbers.contains(name)) throw std::out_of_range(weapon.name + ": нет параметра " + name);
        const auto value = static_cast<float>(weapon.numbers.at(name).value);
        if (!(value >= 0.0f)) throw std::invalid_argument(weapon.name + ": " + name + " меньше нуля");
        return value;
    };
    Arm arm;
    arm.kind = weapon.kind;
    arm.spread_rad = read("spread_mrad") * 0.001f;
    arm.near_miss_m = read("near_miss_m");
    if (weapon.kind == WeaponKind::SmallArm) {
        arm.max_speed_mps = read("muzzle_velocity_mps");
        arm.shot_audible_m = read("shot_audible_m");
        arm.crack_audible_m = read("crack_audible_m");
        if (arm.max_speed_mps <= 0.0f) throw std::invalid_argument(weapon.name + ": скорость пули должна быть больше нуля");
        return arm;
    }

    arm.elevation_rad = read("elevation_deg") * std::numbers::pi_v<float> / 180.0f;
    arm.explosion_audible_m = read("explosion_audible_m");
    arm.fragment_range_m = read("fragment_range_m");
    // Осколки летят поровну во все стороны. Их столько, чтобы стоящего во весь рост лицом к взрыву
    // на радиусе поражения задело с вероятностью casualty_probability.
    const BodyShape& standing = shapes.at(Stance::Standing, false);
    const float radius = read("casualty_radius_standing_m");
    arm.fragments = -std::log(1.0f - casualty_probability) * 4.0f * std::numbers::pi_v<float> * radius * radius /
                    (2.0f * standing.half_width_m * standing.top_m);
    if (weapon.kind == WeaponKind::Grenade) {
        arm.max_speed_mps = std::sqrt(gravity_mps2 * read("throw_distance_m"));  // под 45 градусов на ровном месте
        arm.fuze_min_s = read("fuze_delay_s") - read("fuze_spread_s");
        arm.fuze_max_s = read("fuze_delay_s") + read("fuze_spread_s");
        if (arm.fuze_min_s <= 0.0f) throw std::invalid_argument(weapon.name + ": запал срабатывает в руке");
    } else {
        arm.max_speed_mps = read("shell_velocity_max_mps");
        arm.incoming_s = read("incoming_sound_s");
        arm.incoming_audible_m = read("incoming_audible_m");
    }
    return arm;
}

}  // namespace

std::vector<Arm> read_arms(const Catalog& catalog, float casualty_probability) {
    if (!(casualty_probability > 0.0f && casualty_probability < 1.0f)) {
        throw std::invalid_argument("casualty_probability должна быть между 0 и 1");
    }
    std::vector<Arm> arms;
    for (const WeaponType& weapon : catalog.weapons) arms.push_back(read_arm(weapon, catalog.body, casualty_probability));
    return arms;
}

}  // namespace callsign
