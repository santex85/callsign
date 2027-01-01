#include <algorithm>
#include <utility>

#include "callsign/app/assemble.hpp"
#include "callsign/loop/battle.hpp"
#include "doctest/doctest.h"

using namespace callsign;

// Сами правила проверяют в tests/state, здесь только то, что состояние подключено к бою.
TEST_CASE("в собранном бою пуля рядом прижимает и пугает бойца") {
    const Catalog catalog = make_data_loader()->load_catalog(CALLSIGN_DATA_DIR);
    const auto rifle = std::find_if(catalog.weapons.begin(), catalog.weapons.end(), [](const WeaponType& w) { return w.name == "АК-74"; });
    REQUIRE(rifle != catalog.weapons.end());

    BattleSetup setup = make_empty_battle(1, 0, 1);
    const Vec3 beside = setup.fighters[0].pose.position + Vec3{0.8f, 0.0f, 1.0f};
    const WeaponId weapon{static_cast<std::uint32_t>(rifle - catalog.weapons.begin())};
    setup.scripted_launches.push_back({1, {std::nullopt, weapon, beside + Vec3{0.0f, 20.0f, 0.0f}, beside}});
    Parts parts = assemble_parts({setup.map, catalog, CALLSIGN_DATA_DIR, {}});
    Battle battle(std::move(setup), std::move(parts), catalog, {});
    for (int i = 0; i < 5; ++i) battle.step();
    const FighterState& state = battle.minds()[0].state;
    CHECK(state.condition == Condition::Active);
    CHECK(state.wounds.empty());
    CHECK(state.suppression > 0.3f);
    CHECK(state.fear > 0.0f);
}

// Одна и та же угроза бойцу каждой стороны. Он помнит одного человека, своего или чужого.
TEST_CASE("в собранном бою противника успокаивают его товарищи, а не враги") {
    const Catalog catalog = make_data_loader()->load_catalog(CALLSIGN_DATA_DIR);
    const auto fear_of = [&](Side side, Side remembered) {
        BattleSetup setup = make_empty_battle(1, 0, 1);
        FighterSpec& fighter = setup.fighters[0];
        fighter.side = side;
        Threat threat;
        threat.danger = 1.0f;
        threat.confidence = 1.0f;
        fighter.knowledge.threats.push_back(threat);
        Contact contact;
        contact.side = remembered;
        contact.confidence = 1.0f;
        fighter.knowledge.contacts.push_back(contact);
        Parts parts = assemble_parts({setup.map, catalog, CALLSIGN_DATA_DIR, {}});
        Battle battle(std::move(setup), std::move(parts), catalog, {});
        battle.run_seconds(5.0);
        return battle.minds()[0].state.fear;
    };
    CHECK(fear_of(Side::Theirs, Side::Theirs) < fear_of(Side::Theirs, Side::Ours));
    CHECK(fear_of(Side::Theirs, Side::Theirs) == fear_of(Side::Ours, Side::Ours));
}
