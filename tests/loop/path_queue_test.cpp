// Сколько бойцов за один шаг ищут путь.
#include <map>
#include <mutex>
#include <set>

#include "callsign/loop/battle.hpp"
#include "doctest/doctest.h"
#include "lively_parts.hpp"

using namespace callsign;

namespace {

struct GoFar final : DecisionPart {
    Decision decide(const DecisionInput& in) const override {
        Decision decision;
        decision.keep_current = in.clock.tick > 1;
        decision.action = {ActionKind::MoveTo, {500, 0, 0}, Stance::Standing};
        return decision;
    }
};

// Путь нужен один раз. Бойцу с номером из runners он нужен заранее, он ещё идёт.
struct Searchers final : Actions {
    std::set<std::uint32_t> runners;
    mutable std::mutex lock;
    mutable std::map<Tick, std::set<std::uint32_t>> searched;

    PathNeed path_need(const ActionInput& in) const override {
        if (!in.progress.route.empty()) return PathNeed::None;
        return runners.contains(in.self.id.value) ? PathNeed::Soon : PathNeed::Now;
    }
    ActionResult advance(const ActionInput& in) const override {
        ActionResult result{in.self.pose, in.self.loadout, in.progress, {}, {}};
        result.progress.elapsed_s += in.clock.dt();
        if (in.progress.route.empty() && in.may_find_path) {
            result.progress.route = {in.progress.action.target};
            const std::lock_guard guard(lock);
            searched[in.clock.tick].insert(in.self.id.value);
        }
        return result;
    }
};

struct Run {
    std::map<Tick, std::set<std::uint32_t>> searched;
    std::uint64_t digest = 0;
};

Run run(unsigned threads, std::uint32_t limit, std::set<std::uint32_t> runners = {}) {
    Parts parts = lively::make_parts();
    parts.decision = std::make_unique<GoFar>();
    auto owned = std::make_unique<Searchers>();
    Searchers& actions = *owned;
    actions.runners = std::move(runners);
    parts.actions = std::move(owned);
    BattleSetup setup;
    for (int i = 0; i < 10; ++i) {
        FighterSpec fighter;
        fighter.pose.position = {100.0f * static_cast<float>(i), 0, 0};
        setup.fighters.push_back(fighter);
    }
    LoopSettings settings;
    settings.threads = threads;
    settings.path_searches_per_tick = limit;
    Battle battle(std::move(setup), std::move(parts), lively::make_catalog(), settings);
    for (int i = 0; i < 8; ++i) battle.step();
    return {actions.searched, battle.digest()};
}

}  // namespace

TEST_CASE("за шаг путь ищут не больше заданного числа бойцов, остальные на следующих шагах") {
    const Run one = run(1, 4);
    CHECK(one.searched == std::map<Tick, std::set<std::uint32_t>>{{1, {0, 1, 2, 3}}, {2, {4, 5, 6, 7}}, {3, {8, 9}}});
    for (const unsigned threads : {2u, 4u, 8u}) {
        const Run many = run(threads, 4);
        CHECK(many.searched == one.searched);
        CHECK(many.digest == one.digest);
    }
    CHECK(run(1, 10).searched.size() == 1);
}

TEST_CASE("первыми путь получают те, кто без него стоит") {
    CHECK(run(1, 4, {0, 1, 2, 3, 4, 5}).searched ==
          std::map<Tick, std::set<std::uint32_t>>{{1, {6, 7, 8, 9}}, {2, {0, 1, 2, 3}}, {3, {4, 5}}});
}

TEST_CASE("ноль поисков за шаг отвергается: никто бы никуда не пошёл") { CHECK_THROWS(run(1, 0)); }
