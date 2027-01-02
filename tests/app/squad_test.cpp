#include <set>

#include "callsign/app/assemble.hpp"
#include "callsign/loop/battle.hpp"
#include "doctest/doctest.h"

using namespace callsign;

TEST_CASE("отделение собирается из тех, кто знает друг друга: командует опытный, задача общая") {
    BattleSetup setup = make_empty_battle(20, 10, 1);
    CHECK(setup.squads.empty());
    setup.fighters[2].state.experience = 1.0f;
    setup.fighters[5].state.experience = 1.0f;
    setup.fighters[5].state.trust_in_commander = 1.0f;
    for (std::uint32_t i = 0; i < 30; ++i) setup.fighters[i].order.place = {static_cast<float>(i), 50.0f, 0.0f};
    form_squads(setup);

    REQUIRE(setup.squads.size() == 5);  // 8, 8 и 4 наших, 8 и 2 чужих
    CHECK(setup.squads[0].members == std::vector<FighterId>{{5}, {2}, {0}, {1}, {3}, {4}, {6}, {7}});
    CHECK(setup.squads[0].task.place == Vec3{4.0f, 50.0f, 0.0f});
    CHECK(setup.squads[2].members == std::vector<FighterId>{{16}, {17}, {18}, {19}});
    CHECK(setup.squads[4].members == std::vector<FighterId>{{28}, {29}});
    for (const SquadSpec& squad : setup.squads) {
        for (const FighterId id : squad.members) CHECK(setup.fighters[id.value].knowledge.contacts.size() == squad.members.size() - 1);
    }

    BattleSetup nobody;
    form_squads(nobody);
    CHECK(nobody.squads.empty());
    form_squads(nobody, 0);
    CHECK(nobody.squads.empty());
}

// Как командует командир, проверяют в tests/squad, здесь только то, что он подключён к бою.
TEST_CASE("в собранном бою командир ведёт своих к цели, и бой повторяется в одном и в нескольких потоках") {
    const Catalog catalog = make_data_loader()->load_catalog(CALLSIGN_DATA_DIR);
    const auto run = [&](unsigned threads) {
        BattleSetup setup = make_empty_battle(8, 8, 1);
        setup.squads.push_back({{}, {OrderKind::Take, setup.fighters[8].pose.position, 5.0f, RiskLimit::Normal}});
        for (std::uint32_t i = 0; i < 8; ++i) setup.squads[0].members.push_back({i});
        Parts parts = assemble_parts({setup.map, catalog, CALLSIGN_DATA_DIR, {}});
        LoopSettings settings;
        settings.threads = threads;
        Battle battle(std::move(setup), std::move(parts), catalog, settings);
        std::set<OrderReason> reasons;
        for (int step = 0; step < 20 * 60; ++step) {
            battle.step();
            for (const Event& event : battle.events()) {
                const auto* given = std::get_if<OrderGiven>(&event.body);
                if (!given) continue;
                CHECK(event.cause == FighterId{0});
                reasons.insert(given->reason);
            }
        }
        CHECK(reasons.contains(OrderReason::NoEnemyKnown));
        CHECK(reasons.contains(OrderReason::EnemyQuiet));
        return battle.digest();
    };
    CHECK(run(1) == run(4));
}
