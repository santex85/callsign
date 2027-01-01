#include <algorithm>
#include <cstdint>
#include <optional>
#include <utility>

#include "callsign/app/assemble.hpp"
#include "callsign/loop/battle.hpp"
#include "doctest/doctest.h"

using namespace callsign;

namespace {

Battle battle(BattleSetup setup, const Catalog& catalog, unsigned threads = 1) {
    Parts parts = assemble_parts({setup.map, catalog, CALLSIGN_DATA_DIR, {}});
    LoopSettings settings;
    settings.threads = threads;
    return Battle(std::move(setup), std::move(parts), catalog, settings);
}

bool fears(const Mind& mind, Side side) {
    return std::any_of(mind.knowledge.contacts.begin(), mind.knowledge.contacts.end(), [&](const Contact& contact) {
        return contact.side == side && std::any_of(mind.knowledge.threats.begin(), mind.knowledge.threats.end(),
                                                   [&](const Threat& threat) { return threat.source == contact.last_position; });
    });
}

}  // namespace

// Сами зрение и память проверяют в tests/perception и tests/knowledge, здесь только то, что они соединены.
TEST_CASE("в собранном бою увиденный враг остаётся в памяти и становится угрозой, у обеих сторон") {
    const Catalog catalog = make_data_loader()->load_catalog(CALLSIGN_DATA_DIR);
    Battle fight = battle(make_empty_battle(1, 1, 1), catalog);
    CHECK(fight.minds()[0].knowledge.contacts.empty());
    fight.run_seconds(60.0);
    CHECK(fears(fight.minds()[0], Side::Theirs));
    CHECK(fears(fight.minds()[1], Side::Ours));
}

TEST_CASE("свой рядом угрозой не становится") {
    const Catalog catalog = make_data_loader()->load_catalog(CALLSIGN_DATA_DIR);
    BattleSetup setup = make_empty_battle(2, 0, 1);
    setup.fighters[1].pose.position = setup.fighters[0].pose.position + Vec3{0.0f, 10.0f, 0.0f};
    Battle fight = battle(std::move(setup), catalog);
    fight.run_seconds(60.0);
    const Knowledge& known = fight.minds()[0].knowledge;
    REQUIRE(known.contacts.size() == 1);
    CHECK(known.contacts[0].side == Side::Ours);
    CHECK(known.threats.empty());
}

TEST_CASE("бой, где все видят и помнят, повторяется в одном и в нескольких потоках") {
    const Catalog catalog = make_data_loader()->load_catalog(CALLSIGN_DATA_DIR);
    const auto run = [&](unsigned threads) {
        Battle fight = battle(make_empty_battle(20, 20, 3), catalog, threads);
        fight.run_seconds(10.0);
        return fight.digest();
    };
    const auto expected = run(1);
    CHECK(run(1) == expected);
    CHECK(run(4) == expected);
}
