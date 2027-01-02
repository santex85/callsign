#pragma once

#include <vector>

#include "callsign/contracts/parts.hpp"
#include "callsign/loop/battle.hpp"

namespace callsign::live {

// Кто выйдет на следующий бой и каким: began это люди до боя, battle он же после конца. Тяжело раненные и погибшие не выйдут.
std::vector<FighterSpec> survivors_of(const std::vector<FighterSpec>& began, const Battle& battle, const StatePart& state);

}  // namespace callsign::live
