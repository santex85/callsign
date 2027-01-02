#include <algorithm>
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

TEST_CASE("к началу боя каждый знает своё отделение, и только его") {
    const BattleSetup setup = make_empty_battle(20, 10, 1);
    for (std::uint32_t me = 0; me < setup.fighters.size(); ++me) {
        const FighterSpec& fighter = setup.fighters[me];
        const std::uint32_t first_of_side = me < 20 ? 0 : 20, last_of_side = me < 20 ? 20 : 30;
        const std::uint32_t first = first_of_side + (me - first_of_side) / 8 * 8, last = std::min(first + 8, last_of_side);
        std::set<std::uint32_t> known;
        for (const Contact& contact : fighter.knowledge.contacts) {
            REQUIRE(contact.subject.has_value());
            known.insert(contact.subject->value);
            CHECK(contact.side == fighter.side);
            CHECK(contact.last_position == setup.fighters[contact.subject->value].pose.position);
        }
        CHECK(known.size() == last - first - 1);
        CHECK(known.size() == fighter.knowledge.contacts.size());
        CHECK_FALSE(known.contains(me));
        CHECK((known.empty() || (*known.begin() >= first && *known.rbegin() < last)));
    }

    // Повторный вызов никого не удваивает.
    BattleSetup again = setup;
    introduce_squads(again);
    CHECK(again.fighters[0].knowledge.contacts.size() == setup.fighters[0].knowledge.contacts.size());
}

TEST_CASE("перед боем сказали, откуда ждать врага и где другие группы, но не где стоит враг") {
    BattleSetup setup = make_empty_battle(20, 10, 1);
    for (std::uint32_t me = 0; me < setup.fighters.size(); ++me) {
        const bool ours = me < 20;
        const auto& told = setup.fighters[me].knowledge.briefing;
        REQUIRE(told.has_value());
        CHECK(told->foe_from.x == doctest::Approx(0.0f));
        CHECK(told->foe_from.y == doctest::Approx(ours ? 1.0f : -1.0f));
        CHECK(told->own_places.size() == (ours ? 2 : 1));  // приказов нет, поэтому у группы одно место
        for (const Vec3& place : told->own_places) CHECK((place.y < 50.0f) == ours);
    }

    BattleSetup alone = make_empty_battle(8, 0, 1);
    CHECK_FALSE(alone.fighters[0].knowledge.briefing.has_value());  // врага нет, и ждать его неоткуда

    setup.fighters[0].knowledge.briefing->foe_from = {1.0f, 0.0f, 0.0f};
    introduce_squads(setup);
    CHECK(setup.fighters[0].knowledge.briefing->foe_from.x == 1.0f);  // сказанное раньше не меняет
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
