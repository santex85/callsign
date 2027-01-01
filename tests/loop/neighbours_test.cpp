// Кого цикл показывает действию рядом с бойцом.
#include <map>
#include <mutex>

#include "callsign/loop/battle.hpp"
#include "doctest/doctest.h"
#include "lively_parts.hpp"

using namespace callsign;

namespace {

struct Watchers final : Actions {
    mutable std::mutex lock;
    mutable std::map<std::pair<Tick, std::uint32_t>, std::vector<Neighbour>> seen;
    ActionResult advance(const ActionInput& in) const override {
        ActionResult result{in.self.pose, in.self.loadout, in.progress, {}, {}};
        result.pose.position.x += 0.1f;  // все идут: видно, чьё положение дошло, прошлого шага или нового
        const std::lock_guard guard(lock);
        seen[{in.clock.tick, in.self.id.value}].assign(in.neighbours.begin(), in.neighbours.end());
        return result;
    }
};

auto run(unsigned threads) {
    Parts parts = lively::make_parts();
    auto owned = std::make_unique<Watchers>();
    const Watchers& watchers = *owned;
    parts.actions = std::move(owned);
    BattleSetup setup;
    setup.seed = 1;
    const auto add = [&](float x, Side side, Condition condition = Condition::Active) {
        FighterSpec fighter;
        fighter.pose.position = {x, 50, 0};
        fighter.side = side;
        fighter.state.condition = condition;
        setup.fighters.push_back(fighter);
    };
    add(50, Side::Ours);
    add(51, Side::Theirs);
    add(52, Side::Ours, Condition::Dead);
    add(57, Side::Ours);
    LoopSettings settings;
    settings.threads = threads;
    Battle battle(setup, std::move(parts), lively::make_catalog(), settings);
    for (int i = 0; i < 3; ++i) battle.step();
    return watchers.seen;
}

}  // namespace

TEST_CASE("рядом видны и свои, и чужие, и убитые, такими, какими были после прошлого шага") {
    const auto seen = run(1);
    const auto& first = seen.at({1, 0});
    REQUIRE(first.size() == 2);
    for (const Neighbour& n : first) {
        CHECK(n.id.value != 0);
        CHECK(n.pose.position.x == doctest::Approx(n.id.value == 1 ? 51.0f : 52.0f));
        CHECK(n.condition == (n.id.value == 1 ? Condition::Active : Condition::Dead));
    }
    const auto& third = seen.at({3, 0});
    REQUIRE(third.size() == 2);
    for (const Neighbour& n : third) CHECK(n.pose.position.x == doctest::Approx(n.id.value == 1 ? 51.2f : 52.0f));
    CHECK(seen.at({1, 1}).size() == 2);
    CHECK(seen.at({1, 3}).empty());
}

TEST_CASE("соседи не зависят от числа потоков") {
    const auto ids = [](const auto& seen) {
        std::map<std::pair<Tick, std::uint32_t>, std::vector<std::pair<std::uint32_t, float>>> short_list;
        for (const auto& [key, near] : seen) {
            for (const Neighbour& n : near) short_list[key].push_back({n.id.value, n.pose.position.x});
        }
        return short_list;
    };
    CHECK(ids(run(1)) == ids(run(4)));
}
