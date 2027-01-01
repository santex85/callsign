#include <algorithm>
#include <cstdint>
#include <utility>

#include "callsign/app/assemble.hpp"
#include "callsign/loop/battle.hpp"
#include "doctest/doctest.h"

using namespace callsign;

// Сам выбор проверяют в tests/decision, здесь только то, что решения подключены к бою у обеих сторон.
TEST_CASE("в собранном бою бойцы сами открывают огонь, и бой повторяется в одном и в нескольких потоках") {
    const Catalog catalog = make_data_loader()->load_catalog(CALLSIGN_DATA_DIR);
    const auto rifle = std::find_if(catalog.weapons.begin(), catalog.weapons.end(), [](const WeaponType& w) { return w.name == "АК-74"; });
    REQUIRE(rifle != catalog.weapons.end());
    const WeaponId weapon{static_cast<std::uint32_t>(rifle - catalog.weapons.begin())};

    const auto run = [&](unsigned threads) {
        BattleSetup setup = make_empty_battle(4, 4, 1);
        for (FighterSpec& fighter : setup.fighters) {
            fighter.loadout.weapon = weapon;
            fighter.loadout.rounds_loaded = 30;
            fighter.loadout.rounds_spare = 90;
        }
        Parts parts = assemble_parts({setup.map, catalog, CALLSIGN_DATA_DIR, {}});
        LoopSettings settings;
        settings.threads = threads;
        Battle battle(std::move(setup), std::move(parts), catalog, settings);
        bool fired[2] = {};
        for (int step = 0; step < 20 * 60; ++step) {
            battle.step();
            for (const Event& event : battle.events()) {
                if (event.cause && std::holds_alternative<ShotFired>(event.body)) fired[event.cause->value < 4 ? 0 : 1] = true;
            }
        }
        CHECK(fired[0]);
        CHECK(fired[1]);
        return battle.digest();
    };
    CHECK(run(1) == run(4));
}
