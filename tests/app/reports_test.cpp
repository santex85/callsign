#include "callsign/app/assemble.hpp"
#include "callsign/loop/battle.hpp"
#include "doctest/doctest.h"

using namespace callsign;

namespace {

// Командир сидит за глухой стеной в пять метров, боец стоит у её края и видит поле за ней. Враги далеко за стеной.
BattleSetup behind_the_wall() {
    BattleSetup setup = make_empty_battle(2, 1, 1);
    setup.map.obstacles.push_back({{0, 30, 0}, {60, 31, 5}, Material::Concrete});
    setup.fighters[0].pose.position = {30, 27, 0};
    setup.fighters[1].pose.position = {64, 27, 0};
    setup.fighters[2].pose.position = {64, 90, 0};
    for (FighterSpec& fighter : setup.fighters) {
        fighter.order = {OrderKind::Hold, fighter.pose.position, 2.0f, RiskLimit::AtAnyCost};
        fighter.loadout = {};
        fighter.loadout.weapon = {0};
    }
    for (std::size_t i = 0; i < 2; ++i) {
        Contact& mate = setup.fighters[i].knowledge.contacts.at(0);
        mate.last_position = setup.fighters[1 - i].pose.position;
    }
    setup.squads.push_back({{{0}, {1}}, {OrderKind::Hold, {30, 27, 0}, 5.0f, RiskLimit::Normal}});
    return setup;
}

}  // namespace

TEST_CASE("в собранном бою командир узнаёт от бойца о враге, которого сам не видел, с ошибкой докладчика") {
    const Catalog catalog = make_data_loader()->load_catalog(CALLSIGN_DATA_DIR);
    BattleSetup setup = behind_the_wall();
    Parts parts = assemble_parts({setup.map, catalog, CALLSIGN_DATA_DIR, {}});
    Battle battle(std::move(setup), std::move(parts), catalog, {});
    for (int step = 0; step < 20 * 30; ++step) {
        battle.step();
        for (const Event& event : battle.events()) {
            const auto* given = std::get_if<ReportGiven>(&event.body);
            if (!given || given->kind != ReportKind::Enemy) continue;
            const auto enemies = [&] {
                std::vector<Contact> found;
                for (const Contact& c : battle.minds()[0].knowledge.contacts) {
                    CHECK(c.subject != FighterId{2});
                    if (c.side == Side::Theirs) found.push_back(c);
                }
                return found;
            };
            CHECK(given->place_error_m > 0.0f);
            CHECK(enemies().empty());
            battle.step();
            REQUIRE(enemies().size() == 1);
            CHECK(enemies()[0].last_position == given->place);
            CHECK(enemies()[0].position_error_m == given->place_error_m);
            return;
        }
    }
    FAIL("доклада не было");
}
