#include <algorithm>
#include <utility>

#include "callsign/app/assemble.hpp"
#include "callsign/loop/battle.hpp"
#include "doctest/doctest.h"

using namespace callsign;

// Сам полёт проверяют в tests/ballistics, здесь только то, что стрельба подключена к бою.
TEST_CASE("в собранном бою пуля по сценарию долетает и ранит") {
    const Catalog catalog = make_data_loader()->load_catalog(CALLSIGN_DATA_DIR);
    const auto rifle = std::find_if(catalog.weapons.begin(), catalog.weapons.end(), [](const WeaponType& w) { return w.name == "АК-74"; });
    REQUIRE(rifle != catalog.weapons.end());

    BattleSetup setup = make_empty_battle(1, 0, 1);
    const Vec3 chest = setup.fighters[0].pose.position + Vec3{0.0f, 0.0f, 1.0f};
    const WeaponId weapon{static_cast<std::uint32_t>(rifle - catalog.weapons.begin())};
    setup.scripted_launches.push_back({1, {std::nullopt, weapon, chest + Vec3{0.0f, 20.0f, 0.0f}, chest}});
    Parts parts = assemble_parts({setup.map, catalog, CALLSIGN_DATA_DIR, {}});
    Battle battle(std::move(setup), std::move(parts), catalog, {});
    battle.step();
    CHECK(std::any_of(battle.events().begin(), battle.events().end(),
                      [](const Event& e) { return std::holds_alternative<Hit>(e.body); }));
}
