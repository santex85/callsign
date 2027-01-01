#include <algorithm>
#include <memory>
#include <set>
#include <utility>

#include "callsign/app/assemble.hpp"
#include "callsign/loop/battle.hpp"
#include "callsign/terrain/terrain.hpp"
#include "doctest/doctest.h"
#include "measure.hpp"

using namespace callsign;
using namespace callsign::scale;

namespace {

Catalog catalog() { return make_data_loader()->load_catalog(CALLSIGN_DATA_DIR); }

// Времени здесь не проверяем: оно зависит от компьютера и от соседних проверок.
RunResult run(const BigBattle& wanted, unsigned threads, bool timers = true) {
    const Catalog all = catalog();
    return run_battle(make_big_battle(wanted, all, CALLSIGN_DATA_DIR), all, CALLSIGN_DATA_DIR, wanted.seconds, {.threads = threads, .part_timers = timers});
}

}  // namespace

// Бои здесь короткие и небольшие, чтобы не задерживать ./check.sh. 200 на 200 и 500 на 500 сверяет measure.sh.
TEST_CASE("большой бой повторяется на разном числе потоков, днём и ночью") {
    for (const BigBattle& wanted : {BigBattle{.per_side = 100, .ground = Ground::Open, .seconds = 1.0},
                                    BigBattle{.per_side = 20, .ground = Ground::Copies, .night = true, .seconds = 2.0}}) {
        CAPTURE(wanted.per_side);
        const RunResult one = run(wanted, 1);
        CHECK(one.digests.size() == static_cast<std::size_t>(wanted.seconds));
        CHECK(one.near_misses > 0);  // иначе мерили бы тихое поле
        CHECK(one.decisions > 0);
        for (const unsigned threads : {4u, 15u}) CHECK(first_difference(one, run(wanted, threads)) == 0);
    }
}

TEST_CASE("секундомер не меняет бой") {
    const BigBattle wanted{.per_side = 20, .seconds = 2.0};
    CHECK(first_difference(run(wanted, 1, true), run(wanted, 1, false)) == 0);
}

TEST_CASE("залп задевает почти всех в один шаг, и все остаются в строю") {
    for (const Ground kind : {Ground::Open, Ground::Copies}) {
        const Catalog all = catalog();
        const BattleSetup setup = make_big_battle({.per_side = 20, .ground = kind, .shots_per_minute = 0}, all, CALLSIGN_DATA_DIR);
        Battle battle(setup, without_losses(with_volleys(assemble_parts({setup.map, all, CALLSIGN_DATA_DIR, {}}), setup.fighters.front().loadout.weapon)), all, {});
        std::size_t most = 0;
        for (int i = 0; i < 45; ++i) {
            battle.step();
            std::set<std::uint32_t> missed;
            for (const Event& event : battle.events()) {
                CHECK_FALSE(std::holds_alternative<Hit>(event.body));
                if (const auto* miss = std::get_if<NearMiss>(&event.body)) missed.insert(miss->target.value);
            }
            most = std::max(most, missed.size());
        }
        CHECK(most >= 38);
        CHECK(std::all_of(battle.bodies().begin(), battle.bodies().end(), [](const Body& b) { return b.condition == Condition::Active; }));
    }
}

TEST_CASE("секундомер передаёт и вопросы, на которые у части есть ответ по умолчанию") {
    struct Eager final : Actions {
        ActionResult advance(const ActionInput&) const override { return {}; }
        PathNeed path_need(const ActionInput&) const override { return PathNeed::Now; }
    };
    struct Halfway final : Navigation {
        std::optional<std::vector<Vec3>> find_path(const PathQuery&) const override { return std::nullopt; }
        std::optional<std::vector<Vec3>> find_path_start(const PathQuery& query) const override { return std::vector<Vec3>{query.to}; }
        std::vector<CoverSpot> find_cover(const CoverQuery&) const override { return {}; }
    };
    PartTimes times;
    Parts parts;
    parts.actions = std::make_unique<Eager>();
    parts.navigation = std::make_unique<Halfway>();
    parts = with_timers(std::move(parts), times);

    const Body body;
    const Character character;
    const FighterState state;
    const ActionProgress progress;
    CHECK(parts.actions->path_need({{}, RandomSource(1, 1).stream(RandomUse::Actions, {}), body, character, state, progress}) == PathNeed::Now);
    CHECK(parts.navigation->find_path_start({}).has_value());
}

TEST_CASE("разошедшиеся бои названы по секунде") {
    RunResult a;
    a.digests = {1, 2, 3};
    RunResult b = a;
    CHECK(first_difference(a, b) == 0);
    b.digests[1] = 7;
    CHECK(first_difference(a, b) == 2);
    b.digests = {1, 2};
    CHECK(first_difference(a, b) == 3);
}

TEST_CASE("все стоят на земле, порознь, не в дереве и на своей половине") {
    const Catalog all = catalog();
    for (const Ground kind : {Ground::Open, Ground::Copies}) {
        for (const std::uint32_t side : {1u, 100u, 200u, 500u}) {
            CAPTURE(side);
            const BattleSetup setup = make_big_battle({.per_side = side, .ground = kind}, all, CALLSIGN_DATA_DIR);
            REQUIRE(setup.fighters.size() == 2 * side);
            const auto land = make_terrain(setup.map);
            std::set<std::pair<float, float>> places;
            for (std::uint32_t i = 0; i < 2 * side; ++i) {
                const FighterSpec& f = setup.fighters[i];
                const Vec3 p = f.pose.position;
                CHECK((f.side == Side::Ours) == (i < side));
                CHECK((p.y < setup.map.depth_m() / 2.0f) == (i < side));
                CHECK(land->contains(ground(p)));
                CHECK(p.z == land->height_at(ground(p)));
                CHECK(std::none_of(setup.map.obstacles.begin(), setup.map.obstacles.end(), [&](const Obstacle& o) {
                    return p.x > o.min.x && p.x < o.max.x && p.y > o.min.y && p.y < o.max.y;
                }));
                places.insert({p.x, p.y});
            }
            CHECK(places.size() == setup.fighters.size());
            CHECK(setup.map.width_m() * setup.map.depth_m() / static_cast<float>(2 * side) >= 500.0f);  // не теснее прототипа
        }
    }
}

TEST_CASE("каждый знает своё отделение, и оно стоит рядом") {
    for (const std::uint32_t side : {20u, 100u, 500u}) {
        CAPTURE(side);
        const BattleSetup setup = make_big_battle({.per_side = side, .ground = Ground::Copies}, catalog(), CALLSIGN_DATA_DIR);
        for (std::uint32_t i = 0; i < 2 * side; ++i) {
            const FighterSpec& f = setup.fighters[i];
            const std::uint32_t place_in_side = i % side;
            const std::uint32_t squad = std::min(8u, side - place_in_side / 8 * 8);
            CHECK(f.knowledge.contacts.size() == squad - 1);
            for (const Contact& mate : f.knowledge.contacts) {
                CHECK(mate.side == f.side);
                CHECK(length(mate.last_position - f.pose.position) < 200.0f);  // ловит отделение, разорванное по краям карты; само число условное
            }
        }
    }
}

TEST_CASE("стрельба по расписанию: сколько попросили, столько и выстрелов") {
    const BattleSetup quiet = make_big_battle({.per_side = 5, .shots_per_minute = 0}, catalog(), CALLSIGN_DATA_DIR);
    CHECK(quiet.scripted_launches.empty());
    const BattleSetup loud = make_big_battle({.per_side = 5, .shots_per_minute = 30, .seconds = 60.0}, catalog(), CALLSIGN_DATA_DIR);
    CHECK(loud.scripted_launches.size() == 10 * 30);
}

TEST_CASE("заглушки отличаются от настоящих частей") {
    const Catalog all = catalog();
    const MapDesc map = make_flat_map(25.0f, 25.0f);
    const auto has = [](const std::vector<std::string>& names, const char* name) {
        return std::find(names.begin(), names.end(), name) != names.end();
    };
    // Без папки данных состояние это заглушка, с папкой настоящее. Земля настоящая всегда.
    CHECK(has(stub_names(assemble_parts({map, {}, {}, {}})), "состояние"));
    const auto real = stub_names(assemble_parts({map, all, CALLSIGN_DATA_DIR, {}}));
    CHECK_FALSE(has(real, "состояние"));
    CHECK_FALSE(has(real, "земля"));
}
