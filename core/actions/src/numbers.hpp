#pragma once

#include <vector>

#include "callsign/contracts/catalog.hpp"

namespace callsign {

// Числа из data/actions/numbers.toml. Что они значат, сказано там же.
struct ActionNumbers {
    float run_mps = 0, crouch_mps = 0, crawl_mps = 0;
    float climb_mps = 0, drop_mps = 0, step_m = 0, climb_max_m = 0;
    float turn_radps = 0;
    float expose_s = 0, hide_s = 0;
    float stand_from_crouch_s = 0, crouch_from_prone_s = 0, crouch_from_stand_s = 0, prone_from_crouch_s = 0;
    float fatigue_speed_loss = 0, leg_wound_speed_loss = 0;
    float other_wound_share = 0, treated_wound_share = 0;
    float under_fire_error = 0, fear_error = 0, novice_error = 0, fatigue_error = 0, arm_wound_error = 0;
    float unknown_aim_m = 0, aim_margin_m = 0, look_height_m = 0;
    float stress_slowdown = 0, arm_wound_slowdown = 0, novice_slowdown = 0;
    float undisciplined_burst = 0, fear_burst = 0, thrifty_magazines = 0, thrifty_burst = 0;
    float fumble_chance = 0;
    float peek_s = 0;
    float throw_s = 0, draw_s = 0, throw_error_mrad = 0, throw_stress_error = 0, release_m = 0;
    float bandage_s = 0, bandage_power = 0;
    float resume_m = 0;
    float patience_s = 0;
    float squeeze_share = 0;
    float taken_near_m = 0;
    float footstep_s = 0, run_audible_m = 0, crouch_audible_m = 0, crawl_audible_m = 0, reload_audible_m = 0;
};

ActionNumbers read_numbers(const ParameterTable& table);

// Числа одного оружия. Ноль: к этому виду оружия число не относится.
struct ActionWeapon {
    WeaponKind kind = WeaponKind::SmallArm;
    int magazine = 0;
    float shot_interval_s = 0;  // между выстрелами в очереди
    float aim_s = 0;            // прицеливание перед очередью
    float burst_mean = 0;
    int burst_max = 0;
    float aim_error_rad = 0;
    float reload_s = 0;

    float throw_distance_m = 0;
    float throw_elevation_rad = 0;
};

std::vector<ActionWeapon> read_weapons(const Catalog& catalog);

}  // namespace callsign
