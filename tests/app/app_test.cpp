#include <set>
#include <utility>

#include "callsign/app/assemble.hpp"
#include "callsign/loop/battle.hpp"
#include "doctest/doctest.h"

using namespace callsign;

namespace {

std::uint64_t empty_battle(std::uint32_t side, unsigned threads, double seconds) {
    BattleSetup setup = make_empty_battle(side, side, 1);
    const Catalog catalog = make_data_loader()->load_catalog(CALLSIGN_DATA_DIR);
    Parts parts = assemble_parts({setup.map, catalog, CALLSIGN_DATA_DIR, {}});
    LoopSettings settings;
    settings.threads = threads;
    Battle battle(std::move(setup), std::move(parts), catalog, settings);
    battle.run_seconds(seconds);
    return battle.digest();
}

}  // namespace

TEST_CASE("пустой бой на 60 секунд повторяется в одном и в нескольких потоках") {
    const auto expected = empty_battle(8, 1, 60.0);
    CHECK(empty_battle(8, 1, 60.0) == expected);
    CHECK(empty_battle(8, 4, 60.0) == expected);
    CHECK(empty_battle(8, 4, 60.0) == expected);
}

TEST_CASE("число бойцов задаётся настройкой, все стоят на карте в разных местах") {
    for (const auto& [ours, theirs] : {std::pair{0u, 0u}, {1u, 0u}, {8u, 12u}, {100u, 100u}, {500u, 500u}}) {
        const BattleSetup setup = make_empty_battle(ours, theirs, 1);
        REQUIRE(setup.fighters.size() == ours + theirs);
        const Parts parts = assemble_parts({setup.map, {}, {}, {}});
        std::set<std::pair<float, float>> places;
        for (const FighterSpec& fighter : setup.fighters) {
            const Vec2 place = ground(fighter.pose.position);
            CHECK(parts.terrain->contains(place));
            places.insert({place.x, place.y});
        }
        CHECK(places.size() == setup.fighters.size());
    }
}
