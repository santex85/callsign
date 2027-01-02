#include "callsign/app/assemble.hpp"
#include "callsign/loop/battle.hpp"
#include "doctest/doctest.h"

using namespace callsign;

namespace {

struct Walk {
    int tripped = 0;
    int exploded = 0;
    bool knows = false;
};

// Боец идёт через растяжку по приказу.
Walk walk_over(bool knows, std::uint64_t seed) {
    const Catalog catalog = make_data_loader()->load_catalog(CALLSIGN_DATA_DIR);
    BattleSetup setup = make_empty_battle(1, 0, seed);
    setup.map.tripwires.push_back({{45, 50, 0}, {55, 50, 0}, Side::Theirs});
    setup.map.tripwire_charge = "Ф-1";
    setup.fighters[0].pose.position = {50, 47, 0};
    setup.fighters[0].order = {OrderKind::Take, {50, 56, 0}, 1.0f, RiskLimit::AtAnyCost};
    setup.fighters[0].loadout = {};
    if (knows) setup.fighters[0].knowledge.tripwires = setup.map.tripwires;
    Parts parts = assemble_parts({setup.map, catalog, CALLSIGN_DATA_DIR, {}});
    Battle battle(std::move(setup), std::move(parts), catalog, {});
    Walk walk;
    for (int step = 0; step < 20 * 30; ++step) {
        battle.step();
        for (const Event& event : battle.events()) {
            walk.tripped += std::holds_alternative<WireTripped>(event.body) ? 1 : 0;
            walk.exploded += std::holds_alternative<Explosion>(event.body) ? 1 : 0;
        }
    }
    walk.knows = !battle.minds()[0].knowledge.tripwires.empty();
    return walk;
}

}  // namespace

TEST_CASE("о растяжке знает: перешагивает, взрыва нет") {
    const Walk walk = walk_over(true, 1);
    CHECK(walk.tripped == 0);
    CHECK(walk.exploded == 0);
}

TEST_CASE("о растяжке не знает: или замечает её сам, или задевает, и она взрывается один раз") {
    int tripped = 0;
    for (std::uint64_t seed = 1; seed <= 8; ++seed) {
        const Walk walk = walk_over(false, seed);
        CHECK(walk.knows);
        CHECK(walk.tripped <= 1);
        CHECK(walk.exploded == walk.tripped);
        tripped += walk.tripped;
    }
    CHECK(tripped > 0);
}
