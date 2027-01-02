#pragma once

#include <optional>
#include <vector>

#include "callsign/contracts/parts.hpp"

namespace callsign {

float flat_distance(Vec3 a, Vec3 b);
const Contact* contact_of(const Knowledge& knowledge, FighterId id);

// Кто командует, по мнению бойца: старший из тех, о ком он не знает, что они выбыли. Кого просто не видит, тот для него жив.
std::optional<FighterId> commander_of(const CommandInput& input);

struct ReportNumbers {
    float voice_m, say_s, say_experience, fresh_s, moved_m, moved_s, again_s, low_ammo_share;
    explicit ReportNumbers(const ParameterTable& table);
};

// Что боец сейчас скажет командиру: за раз одно, самое важное. В spoken кладёт, что уже сказано.
std::vector<ReportGiven> report(const ReportNumbers& numbers, const CommandInput& input, FighterId commander, Spoken& spoken);

}  // namespace callsign
