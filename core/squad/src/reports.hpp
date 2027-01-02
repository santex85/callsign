#pragma once

#include <optional>
#include <vector>

#include "callsign/contracts/parts.hpp"

namespace callsign {

float flat_distance(Vec3 a, Vec3 b);
const Contact* contact_of(const Knowledge& knowledge, FighterId id);

constexpr float radio_m = 1000.0f;  // по рации слышно во всём бою

struct ReportNumbers {
    float voice_m, silence_s, heir_s, say_s, say_experience, fresh_s, moved_m, moved_s, again_s, low_ammo_share, noise_m, noise_error_m;
    explicit ReportNumbers(const ParameterTable& table);
};

// Кто командует, по мнению бойца: старший из тех, о ком он не знает, что они выбыли. Кого просто не видит, тот для него жив.
std::optional<FighterId> commander_of(const ReportNumbers& numbers, const CommandInput& input);

// Что боец сейчас скажет командиру: за раз одно, самое важное. В spoken кладёт, что уже сказано.
std::vector<ReportGiven> report(const ReportNumbers& numbers, const CommandInput& input, FighterId commander, Spoken& spoken);

}  // namespace callsign
