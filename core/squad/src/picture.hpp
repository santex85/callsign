#pragma once

#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

#include "callsign/contracts/parts.hpp"

namespace callsign {

struct SquadNumbers {
    float voice_m, repeat_s;
    float enemy_confidence, own_near_m, calm_s, aim_keep_m, cover_radius_m;
    float assess_s, assess_experience, pin_s, pin_initiative, quiet_s, bound_s;
    float bound_m, bound_least_m, landing_m, cover_search_m, lane_m;
    float lively_s, press_s, fail_s, aim_error_m, near_m, settle_s, aid_s, lift_m, cover_leave_s;
    float approach_s, soften_s, fire_s, leg_s, way_length_cost, wire_cost, throw_share, sight_m, stall_s, leave_losses, shock_s, shock_losses, leave_taken, regain_s, leave_composure, leave_fear, rally_radius_m;

    explicit SquadNumbers(const ParameterTable& table) {
        const auto read = [&](const char* name, float& into, float min, float max) {
            into = static_cast<float>(table.at(name).value);
            if (!(into >= min && into <= max)) throw std::invalid_argument(std::string("отделение: не подходит ") + name);
        };
        const auto metres = [&](const char* name, float& into) { read(name, into, 0.1f, 1000.0f); };
        const auto time = [&](const char* name, float& into) { read(name, into, 0.1f, 3600.0f); };
        const auto spread = [&](const char* name, float& into) { read(name, into, 1.0f, 10.0f); };
        metres("voice_m", voice_m);
        time("repeat_s", repeat_s);
        read("enemy_confidence", enemy_confidence, 0.01f, 1.0f);
        metres("own_near_m", own_near_m);
        time("calm_s", calm_s);
        metres("aim_keep_m", aim_keep_m);
        metres("cover_radius_m", cover_radius_m);
        time("assess_s", assess_s);
        spread("assess_experience", assess_experience);
        time("pin_s", pin_s);
        spread("pin_initiative", pin_initiative);
        time("quiet_s", quiet_s);
        time("bound_s", bound_s);
        metres("bound_m", bound_m);
        metres("bound_least_m", bound_least_m);
        metres("landing_m", landing_m);
        metres("cover_search_m", cover_search_m);
        metres("lane_m", lane_m);
        time("lively_s", lively_s);
        time("press_s", press_s);
        time("fail_s", fail_s);
        metres("aim_error_m", aim_error_m);
        metres("near_m", near_m);
        time("settle_s", settle_s);
        time("aid_s", aid_s);
        metres("lift_m", lift_m);
        time("cover_leave_s", cover_leave_s);
        time("approach_s", approach_s);
        read("soften_s", soften_s, 0.0f, 3600.0f);
        read("fire_s", fire_s, 0.0f, 3600.0f);
        time("leg_s", leg_s);
        metres("sight_m", sight_m);
        read("way_length_cost", way_length_cost, 0.0f, 10.0f);
        read("wire_cost", wire_cost, 0.0f, 1000.0f);
        read("throw_share", throw_share, 1.0f, 10.0f);
        time("stall_s", stall_s);
        read("leave_losses", leave_losses, 0.05f, 1.0f);
        time("shock_s", shock_s);
        read("shock_losses", shock_losses, 1.0f, 100.0f);
        spread("leave_taken", leave_taken);
        time("regain_s", regain_s);
        spread("leave_composure", leave_composure);
        read("leave_fear", leave_fear, 0.0f, 0.95f);
        metres("rally_radius_m", rally_radius_m);
    }
};

// Картина боя в голове командира: из того, что видел сам, слышал и что ему доложили. Может быть неверной.
class Picture {
public:
    struct Man {
        std::optional<Vec3> place;   // пусто: выбыл или неизвестно где
        std::optional<Vec3> fallen;  // лежит тяжело раненный
        float quiet_s = 0.0f;        // сколько не слышно его стрельбы
        bool low_ammo = false;
    };
    // Место, откуда враг может бить: показанный окоп или замеченный враг.
    struct Danger {
        Vec3 place;
        float error_m = 0.0f;
        float alive_s = 0.0f;  // сколько оттуда нет признаков жизни
        bool known = false;    // там точно кого-то замечали
    };

    Picture(const SquadNumbers& numbers, const Terrain& terrain, const CommandInput& input);

    bool is_foe(const Contact& c) const;
    bool is_known_foe(const Contact& c) const;
    float unseen_s(const Contact& c) const;  // сколько его не видел и не слышал сам и никто не докладывал
    bool bullets_near() const;  // по самому командиру стреляют

    std::vector<Man> men;  // по порядку SquadSpec::members
    std::vector<Danger> dangers;

private:
    float past_s(Tick since) const { return static_cast<float>(in_.clock.tick - since) * in_.clock.dt(); }
    Man man(FighterId id) const;
    void add(const Contact& c);

    const SquadNumbers& n_;
    const Terrain& terrain_;
    const CommandInput& in_;
};

// Расстояние по земле от места до отрезка.
float distance_to_way(Vec3 place, Vec3 from, Vec3 to);

}  // namespace callsign
