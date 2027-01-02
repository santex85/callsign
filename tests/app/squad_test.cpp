#include <set>

#include "callsign/app/assemble.hpp"
#include "callsign/loop/battle.hpp"
#include "doctest/doctest.h"

using namespace callsign;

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
