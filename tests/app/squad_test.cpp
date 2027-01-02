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

TEST_CASE("в собранном бою прикрывающий бьёт по месту, где помнит врага: сначала очередь, потом одиночные") {
    const Catalog catalog = make_data_loader()->load_catalog(CALLSIGN_DATA_DIR);
    BattleSetup setup = make_empty_battle(1, 0, 1);
    FighterSpec& fighter = setup.fighters[0];
    fighter.loadout.weapon = {0};
    fighter.loadout.rounds_loaded = 30;
    fighter.loadout.rounds_spare = 120;
    REQUIRE(catalog.weapons[0].kind == WeaponKind::SmallArm);
    Contact enemy;
    enemy.side = Side::Theirs;
    enemy.last_position = fighter.pose.position + Vec3{0.0f, fighter.pose.position.y < 50.0f ? 60.0f : -60.0f, 0.0f};
    enemy.confidence = 1.0f;
    fighter.knowledge.contacts = {enemy};
    fighter.order = {OrderKind::Cover, enemy.last_position, 5.0f, RiskLimit::Normal};
    Parts parts = assemble_parts({setup.map, catalog, CALLSIGN_DATA_DIR, {}});
    Battle battle(std::move(setup), std::move(parts), catalog, {});
    std::vector<std::uint32_t> rounds;
    for (int step = 0; step < 20 * 30; ++step) {
        battle.step();
        for (const Event& event : battle.events()) {
            if (std::holds_alternative<ShotFired>(event.body)) rounds.push_back(battle.minds()[0].activity.action.rounds);
        }
    }
    REQUIRE(rounds.size() > 4);
    CHECK(rounds.front() == 4);
    CHECK(rounds.back() == 1);
    CHECK(rounds.size() <= 30);
}
