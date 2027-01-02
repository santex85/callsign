#include "numbers.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <string>

#include "callsign/contracts/formulas.hpp"

namespace callsign {

ActionNumbers read_numbers(const ParameterTable& table) {
    ActionNumbers n;
    const auto read = [&](const char* name, float& into, float above) {
        into = static_cast<float>(table.at(name).value);
        if (!(into >= above)) throw std::invalid_argument(std::string("действия: слишком маленькое число ") + name);
    };
    constexpr float positive = 1e-3f;
    for (const auto& [name, into] : {std::pair<const char*, float*>{"run_mps", &n.run_mps}, {"crouch_mps", &n.crouch_mps},
                                     {"crawl_mps", &n.crawl_mps}, {"climb_mps", &n.climb_mps}, {"drop_mps", &n.drop_mps},
                                     {"turn_radps", &n.turn_radps}, {"footstep_s", &n.footstep_s}, {"bandage_power", &n.bandage_power}}) {
        read(name, *into, positive);
    }
    // Множители: меньше единицы перевернули бы смысл.
    for (const auto& [name, into] : {std::pair<const char*, float*>{"under_fire_error", &n.under_fire_error}, {"fear_error", &n.fear_error},
                                     {"novice_error", &n.novice_error}, {"fatigue_error", &n.fatigue_error},
                                     {"novice_slowdown", &n.novice_slowdown}, {"undisciplined_burst", &n.undisciplined_burst},
                                     {"fear_burst", &n.fear_burst}}) {
        read(name, *into, 1.0f);
    }
    for (const auto& [name, into] : {std::pair<const char*, float*>{"step_m", &n.step_m}, {"climb_max_m", &n.climb_max_m},
                                     {"expose_s", &n.expose_s}, {"hide_s", &n.hide_s}, {"stand_from_crouch_s", &n.stand_from_crouch_s},
                                     {"crouch_from_prone_s", &n.crouch_from_prone_s}, {"crouch_from_stand_s", &n.crouch_from_stand_s},
                                     {"prone_from_crouch_s", &n.prone_from_crouch_s}, {"unknown_aim_m", &n.unknown_aim_m},
                                     {"aim_margin_m", &n.aim_margin_m}, {"look_height_m", &n.look_height_m}, {"arm_wound_error", &n.arm_wound_error},
                                     {"stress_slowdown", &n.stress_slowdown}, {"arm_wound_slowdown", &n.arm_wound_slowdown},
                                     {"thrifty_magazines", &n.thrifty_magazines}, {"peek_s", &n.peek_s}, {"throw_s", &n.throw_s}, {"draw_s", &n.draw_s},
                                     {"throw_error_mrad", &n.throw_error_mrad}, {"throw_stress_error", &n.throw_stress_error},
                                     {"release_m", &n.release_m}, {"bandage_s", &n.bandage_s}, {"resume_m", &n.resume_m},
                                     {"patience_s", &n.patience_s}, {"squeeze_share", &n.squeeze_share}, {"taken_near_m", &n.taken_near_m},
                                     {"run_audible_m", &n.run_audible_m}, {"crouch_audible_m", &n.crouch_audible_m},
                                     {"crawl_audible_m", &n.crawl_audible_m}, {"reload_audible_m", &n.reload_audible_m}}) {
        read(name, *into, 0.0f);
    }
    for (const auto& [name, into] : {std::pair<const char*, float*>{"fatigue_speed_loss", &n.fatigue_speed_loss},
                                     {"leg_wound_speed_loss", &n.leg_wound_speed_loss}, {"other_wound_share", &n.other_wound_share},
                                     {"treated_wound_share", &n.treated_wound_share}, {"thrifty_burst", &n.thrifty_burst},
                                     {"fumble_chance", &n.fumble_chance}}) {
        read(name, *into, 0.0f);
        if (*into > 1.0f) throw std::invalid_argument(std::string("действия: доля больше единицы ") + name);
    }
    if (n.fatigue_speed_loss >= 1.0f || n.leg_wound_speed_loss >= 1.0f) {
        throw std::invalid_argument("действия: потеря скорости должна быть меньше единицы, иначе боец встанет навсегда");
    }
    return n;
}

std::vector<ActionWeapon> read_weapons(const Catalog& catalog) {
    std::vector<ActionWeapon> all;
    for (const WeaponType& type : catalog.weapons) {
        const auto read = [&](const char* name) {
            if (!type.numbers.contains(name)) throw std::out_of_range(type.name + ": нет параметра " + name);
            const auto value = static_cast<float>(type.numbers.at(name).value);
            if (!(value > 0.0f)) throw std::invalid_argument(type.name + ": " + name + " должно быть больше нуля");
            return value;
        };
        ActionWeapon w;
        w.kind = type.kind;
        if (type.kind == WeaponKind::SmallArm) {
            w.magazine = static_cast<int>(read("magazine_rounds"));
            w.burst_mean = read("burst_rounds");
            w.burst_max = static_cast<int>(read("burst_rounds_max"));
            if (w.burst_mean < 1.0f || static_cast<float>(w.burst_max) < w.burst_mean) {
                throw std::invalid_argument(type.name + ": длина очереди должна быть от 1 до burst_rounds_max");
            }
            const bool automatic = w.burst_max > 1;
            w.shot_interval_s = automatic ? 60.0f / read("cyclic_rate_rpm") : 0.0f;
            // Боевая скорострельность это вместе с прицеливанием: на него остаётся то, что не занято самой очередью.
            const float cycle = 60.0f * w.burst_mean / read(automatic ? "practical_rate_burst_rpm" : "practical_rate_single_rpm");
            w.aim_s = std::max(cycle - (w.burst_mean - 1.0f) * w.shot_interval_s, 0.0f);
            w.aim_error_rad = read("aim_error_mrad") * 0.001f;
            w.reload_s = read("reload_s");
        } else if (type.kind == WeaponKind::Grenade) {
            w.throw_distance_m = read("throw_distance_m");
            w.throw_elevation_rad = read("elevation_deg") * pi / 180.0f;
        }
        all.push_back(w);
    }
    return all;
}

}  // namespace callsign
