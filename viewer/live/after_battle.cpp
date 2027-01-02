#include "after_battle.hpp"

namespace callsign::live {

std::vector<FighterSpec> survivors_of(const std::vector<FighterSpec>& began, const Battle& battle, const StatePart& state) {
    std::vector<FighterSpec> survivors;
    for (std::size_t i = 0; i < began.size(); ++i) {
        if (battle.bodies()[i].condition != Condition::Active) continue;
        survivors.push_back(began[i]);
        survivors.back().state = state.after_battle(began[i].character, began[i].state, battle.minds()[i].state);
    }
    return survivors;
}

}  // namespace callsign::live
