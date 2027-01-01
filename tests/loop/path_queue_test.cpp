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
    std::uint32_t late = 0;      // бойцы с меньшими номерами до второго своего решения просто ждут
    bool change_mind = false;    // каждый раз решать заново
    Decision decide(const DecisionInput& in) const override {
        Decision decision;
        if (in.self.id.value < late && in.clock.tick == 1) return decision;
        decision.keep_current = !change_mind && in.clock.tick > 1 && in.activity.action.kind == ActionKind::MoveTo;
        decision.action = {ActionKind::MoveTo, {500, 0, 0}, Stance::Standing};
        return decision;
    }
};

// Путь нужен один раз. Бойцу с номером из runners он нужен заранее, он ещё идёт.
struct Searchers final : Actions {
    std::set<std::uint32_t> runners;
    mutable std::mutex lock;
    mutable std::map<Tick, std::set<std::uint32_t>> searched;

    // Решил то же самое: продолжает начатое, как и настоящие действия.
    static const ActionProgress& current(const ActionInput& in) {
        return in.interrupted && in.interrupted->action.kind == in.progress.action.kind ? *in.interrupted : in.progress;
    }
    PathNeed path_need(const ActionInput& in) const override {
        if (in.progress.action.kind != ActionKind::MoveTo || !current(in).route.empty()) return PathNeed::None;
        return runners.contains(in.self.id.value) ? PathNeed::Soon : PathNeed::Now;
    }
    ActionResult advance(const ActionInput& in) const override {
        ActionResult result{in.self.pose, in.self.loadout, current(in), {}, {}};
        result.progress.phase = ActionPhase::Running;
        result.progress.elapsed_s += in.clock.dt();
        if (path_need(in) != PathNeed::None && in.may_find_path) {
            result.progress.route.assign(1, in.progress.action.target);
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

Run run(unsigned threads, std::uint32_t limit, std::set<std::uint32_t> runners = {}, int count = 10, int ticks = 8,
        std::unique_ptr<GoFar> decision = std::make_unique<GoFar>(), int ours = 1000) {
    Parts parts = lively::make_parts();
    parts.decision = std::move(decision);
    auto owned = std::make_unique<Searchers>();
    Searchers& actions = *owned;
    actions.runners = std::move(runners);
    parts.actions = std::move(owned);
    BattleSetup setup;
    for (int i = 0; i < count; ++i) {
        FighterSpec fighter;
        fighter.pose.position = {100.0f * static_cast<float>(i), 0, 0};
        fighter.side = i < ours ? Side::Ours : Side::Theirs;
        setup.fighters.push_back(fighter);
    }
    LoopSettings settings;
    settings.threads = threads;
    settings.path_searches_per_tick = limit;
    Battle battle(std::move(setup), std::move(parts), lively::make_catalog(), settings);
    for (int i = 0; i < ticks; ++i) battle.step();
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

// Номера в том порядке, в каком получали путь по одному за шаг.
std::vector<std::uint32_t> order_of(const Run& run) {
    std::vector<std::uint32_t> order;
    for (const auto& [tick, who] : run.searched) order.insert(order.end(), who.begin(), who.end());
    return order;
}

TEST_CASE("кто ждёт дольше, того не обгоняют те, кому приказали позже") {
    // Бойцы 5–29 идут с первого шага, а 4, 3, 2, 1, 0 решают идти на шагах с 16 по 20, когда очередь ещё стоит.
    auto decision = std::make_unique<GoFar>();
    decision->late = 5;
    std::vector<std::uint32_t> expected;
    for (std::uint32_t i = 5; i < 30; ++i) expected.push_back(i);
    for (const std::uint32_t i : {4u, 3u, 2u, 1u, 0u}) expected.push_back(i);
    CHECK(order_of(run(1, 1, {}, 30, 40, std::move(decision))) == expected);
}

TEST_CASE("ждал путь и заново решил идти: место в очереди за ним остаётся") {
    // Боец с номером n получает путь на шаге n, а заново решает на шаге 20 - n. У десятого это один и тот же шаг.
    auto decision = std::make_unique<GoFar>();
    decision->late = 1;
    decision->change_mind = true;
    const Run one = run(1, 1, {}, 20, 19, std::move(decision));
    for (std::uint32_t n = 1; n < 20; ++n) CHECK(one.searched.at(static_cast<Tick>(n)) == std::set<std::uint32_t>{n});
}

TEST_CASE("ноль поисков за шаг отвергается: никто бы никуда не пошёл") { CHECK_THROWS(run(1, 0)); }

TEST_CASE("при равном ожидании стороны чередуются, а не идут одна за другой") {
    // 0–4 свои, 5–9 чужие, приказ у всех в один шаг.
    CHECK(run(1, 4, {}, 10, 8, std::make_unique<GoFar>(), 5).searched ==
          std::map<Tick, std::set<std::uint32_t>>{{1, {0, 1, 5, 6}}, {2, {2, 3, 7, 8}}, {3, {4, 9}}});
}
