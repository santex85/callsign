#include <cmath>
#include <functional>
#include <stdexcept>

#include "callsign/loop/battle.hpp"
#include "doctest/doctest.h"
#include "lively_parts.hpp"

using namespace callsign;

namespace {

const Order go{OrderKind::Take, {50, 50, 0}, 5.0f, RiskLimit::Normal};
const Order stay{OrderKind::Hold, {1, 1, 0}, 5.0f, RiskLimit::SparePeople};

struct ScriptedSquad final : SquadPart {
    std::function<std::vector<OrderGiven>(const CommandInput&)> script;
    explicit ScriptedSquad(std::function<std::vector<OrderGiven>(const CommandInput&)> s) : script(std::move(s)) {}
    CommandResult command(const CommandInput& in) const override { return {in.plan, script(in)}; }
};

struct WatchedDecision final : DecisionPart {
    std::function<void(const DecisionInput&)> watch;
    explicit WatchedDecision(std::function<void(const DecisionInput&)> w) : watch(std::move(w)) {}
    Decision decide(const DecisionInput& in) const override {
        watch(in);
        return {};
    }
};

struct Idle final : Actions {
    ActionResult advance(const ActionInput& in) const override { return {in.self.pose, in.self.loadout, in.progress, {}, {}}; }
};

FighterSpec at(float x, const Order& order = {}) {
    FighterSpec fighter;
    fighter.pose.position = {x, 0, 0};
    fighter.order = order;
    return fighter;
}

// Старший командует один раз, на своём первом шаге: всем остальным идти. Слышно на 50 м.
std::vector<OrderGiven> order_once(const CommandInput& in) {
    std::vector<OrderGiven> orders;
    if (in.self.id != in.squad.members.front() || in.clock.tick > 20) return orders;
    for (const FighterId id : in.squad.members) {
        if (id != in.self.id) orders.push_back({id, in.squad.task, in.self.pose.position, 50.0f});
    }
    return orders;
}

Parts parts_with(std::function<std::vector<OrderGiven>(const CommandInput&)> script) {
    Parts parts = lively::make_parts();
    parts.squad = std::make_unique<ScriptedSquad>(std::move(script));
    parts.actions = std::make_unique<Idle>();
    return parts;
}

BattleSetup squad_of(std::vector<FighterSpec> fighters) {
    BattleSetup setup;
    setup.fighters = std::move(fighters);
    setup.squads.push_back({{}, go});
    for (std::uint32_t i = 0; i < setup.fighters.size(); ++i) setup.squads[0].members.push_back({i});
    return setup;
}

Battle battle_of(BattleSetup setup, Parts parts) { return {std::move(setup), std::move(parts), lively::make_catalog(), {}}; }

}  // namespace

TEST_CASE("приказ голосом слышит тот, кто рядом, а дальний остаётся с прежним") {
    Battle battle = battle_of(squad_of({at(0, stay), at(50, stay), at(50.5f, stay)}), parts_with(order_once));
    battle.run_seconds(2.0);
    CHECK(battle.minds()[0].order.kind == OrderKind::Hold);  // себе он не приказывал
    CHECK(battle.minds()[1].order.kind == OrderKind::Take);
    CHECK(battle.minds()[1].order.place == go.place);
    CHECK(battle.minds()[2].order.kind == OrderKind::Hold);
}

TEST_CASE("приказ доходит на следующем шаге, и боец решает сразу, уже с ним") {
    std::vector<std::pair<Tick, OrderKind>> decided;
    Parts parts = parts_with(order_once);
    parts.decision = std::make_unique<WatchedDecision>([&](const DecisionInput& in) {
        if (in.self.id.value == 1) decided.emplace_back(in.clock.tick, in.order.kind);
    });
    Battle battle = battle_of(squad_of({at(0), at(10, stay)}), std::move(parts));
    Tick given = -1;
    while (given < 0) {
        battle.step();
        REQUIRE(battle.clock().tick <= 20);
        if (!battle.events().empty()) given = battle.clock().tick;
    }
    CHECK(battle.events()[0].cause == FighterId{0});
    CHECK(battle.minds()[1].order.kind == OrderKind::Hold);
    battle.step();
    REQUIRE_FALSE(decided.empty());
    CHECK(decided.back() == std::pair{given + 1, OrderKind::Take});
}

TEST_CASE("раненый без сознания и убитый приказа не слышат и не командуют") {
    for (const Condition condition : {Condition::Incapacitated, Condition::Dead}) {
        FighterSpec down = at(10, stay);
        down.state.condition = condition;
        Battle hearing = battle_of(squad_of({at(0), down}), parts_with(order_once));
        hearing.run_seconds(2.0);
        CHECK(hearing.minds()[1].order.kind == OrderKind::Hold);

        Battle commanding = battle_of(squad_of({down, at(10, stay)}), parts_with(order_once));
        commanding.run_seconds(2.0);
        CHECK(commanding.minds()[1].order.kind == OrderKind::Hold);
    }
}

TEST_CASE("командовать спрашивают раз в секунду каждого в отделении и только их, с его же знаниями") {
    std::vector<int> asked(3);
    BattleSetup setup = squad_of({at(0), at(10)});
    setup.fighters.push_back(at(20));  // ни в одном отделении
    setup.fighters[1].knowledge.familiar.push_back({{7, 7, 0}, 3.0f});
    Battle battle = battle_of(std::move(setup), parts_with([&](const CommandInput& in) {
        ++asked[in.self.id.value];
        CHECK(in.squad.members.size() == 2);
        CHECK(in.squad.task.kind == OrderKind::Take);
        CHECK(in.knowledge.familiar.size() == in.self.id.value);
        return std::vector<OrderGiven>{};
    }));
    battle.run_seconds(3.0);
    CHECK(asked == std::vector<int>{3, 3, 0});
}

namespace {

// Два отделения вперемешку. Командиры то и дело велят своим идти в случайное место.
std::vector<std::uint64_t> history(unsigned threads, bool squads, bool silent = false) {
    BattleSetup setup = lively::make_setup(40, 5);
    if (squads) setup.squads.resize(2);
    for (std::uint32_t i = 0; squads && i < 40; ++i) setup.squads[i % 2].members.push_back({i});
    Parts parts = lively::make_parts();
    parts.squad = std::make_unique<ScriptedSquad>([silent](const CommandInput& in) {
        std::vector<OrderGiven> orders;
        if (silent) return orders;
        Random random = in.random;
        for (const FighterId id : in.squad.members) {
            orders.push_back({id, {OrderKind::Take, {random.between(0, 100), random.between(0, 100), 0}, 5.0f}, in.self.pose.position, 50.0f});
        }
        return orders;
    });
    LoopSettings settings;
    settings.threads = threads;
    Battle battle(std::move(setup), std::move(parts), lively::make_catalog(), settings);
    std::vector<std::uint64_t> result;
    for (int i = 0; i < 200; ++i) {
        battle.step();
        result.push_back(battle.digest());
    }
    return result;
}

}  // namespace

TEST_CASE("бой с приказами повторяется при любом числе потоков") {
    const auto expected = history(1, true);
    for (const unsigned threads : {1u, 2u, 4u}) CHECK(history(threads, true) == expected);
    CHECK(history(1, false) != expected);
}

TEST_CASE("пока командир молчит, бой тот же, что без отделений") { CHECK(history(1, true, true) == history(1, false)); }

TEST_CASE("неверный состав отделения отвергается до боя") {
    const auto starts = [](std::vector<SquadSpec> squads, bool with_part = true) {
        BattleSetup setup;
        setup.fighters = {at(0), at(10), at(20)};
        setup.fighters[2].side = Side::Theirs;
        setup.squads = std::move(squads);
        Parts parts = parts_with(order_once);
        if (!with_part) parts.squad.reset();
        battle_of(std::move(setup), std::move(parts));
    };
    const FighterId a{0}, b{1}, enemy{2}, nobody{3};
    CHECK_NOTHROW(starts({{{a, b}, {}}, {{enemy}, {}}}));
    CHECK_THROWS_AS(starts({{{}, {}}}), std::invalid_argument);
    CHECK_THROWS_AS(starts({{{a, nobody}, {}}}), std::invalid_argument);
    CHECK_THROWS_AS(starts({{{a, a}, {}}}), std::invalid_argument);
    CHECK_THROWS_AS(starts({{{a, b}, {}}, {{b}, {}}}), std::invalid_argument);
    CHECK_THROWS_AS(starts({{{a, enemy}, {}}}), std::invalid_argument);
    CHECK_NOTHROW(starts({}, false));
    CHECK_THROWS_AS(starts({{{a, b}, {}}}, false), std::invalid_argument);
}

TEST_CASE("план командира доживает до следующего раза, и у каждого он свой") {
    struct Counting final : SquadPart {
        CommandResult command(const CommandInput& in) const override {
            SquadPlan next = in.plan;
            if (next.since > 0) CHECK(next.moving == in.self.id.value);
            next.since += 1;
            next.moving = static_cast<std::uint8_t>(in.self.id.value);
            if (next.since < 3) return {next, {}};
            return {next, {{in.self.id, stay, in.self.pose.position, 50.0f}}};
        }
    };
    Parts parts = parts_with(order_once);
    parts.squad = std::make_unique<Counting>();
    Battle battle = battle_of(squad_of({at(0), at(10)}), std::move(parts));
    battle.run_seconds(2.0);
    CHECK(battle.minds()[1].order.kind == OrderKind::None);
    battle.run_seconds(1.5);
    CHECK(battle.minds()[1].order.kind == OrderKind::Hold);
}

TEST_CASE("голос командира слышит всё отделение рядом, даже если приказ не ему, а дальние и упавшие не слышат") {
    std::vector<CommandVoice> heard(5);
    FighterSpec down = at(5);
    down.state.condition = Condition::Incapacitated;
    Battle battle = battle_of(squad_of({at(0), at(10), at(50, stay), at(50.5f), down}), parts_with([&](const CommandInput& in) {
        heard[in.self.id.value] = in.voice;
        if (in.self.id.value != 0 || in.clock.tick > 20) return std::vector<OrderGiven>{};
        return std::vector<OrderGiven>{{{1}, go, in.self.pose.position, 50.0f}};
    }));
    battle.run_seconds(3.0);
    const Tick said = heard[1].at;
    CHECK(said > 0);
    CHECK(heard[1].speaker == FighterId{0});
    CHECK(heard[2].at == said);
    CHECK(battle.minds()[2].order.kind == OrderKind::Hold);  // слышал, но приказ не ему
    CHECK(heard[0].at == -1);
    CHECK(heard[3].at == -1);
    CHECK(heard[4].at == -1);
}

TEST_CASE("смена командира попадает в события от имени того, кто её решил") {
    struct Taking final : SquadPart {
        CommandResult command(const CommandInput& in) const override {
            CommandResult result{in.plan, {}};
            if (in.self.id.value == 1 && in.clock.tick <= 20) result.took = TookCommand{{0}, CommanderLost::Silent};
            return result;
        }
    };
    Parts parts = parts_with(order_once);
    parts.squad = std::make_unique<Taking>();
    Battle battle = battle_of(squad_of({at(0), at(10)}), std::move(parts));
    int count = 0;
    for (int step = 0; step < 40; ++step) {
        battle.step();
        for (const Event& event : battle.events()) {
            const auto* took = std::get_if<TookCommand>(&event.body);
            if (!took) continue;
            ++count;
            CHECK(event.cause == FighterId{1});
            CHECK(took->after == FighterId{0});
        }
    }
    CHECK(count == 1);
}

TEST_CASE("приказ чужому, несуществующему бойцу или в место «не число» останавливает бой") {
    const auto run = [](FighterId target, Vec3 place) {
        BattleSetup setup = squad_of({at(0), at(10), at(20)});
        setup.squads[0].members.pop_back();
        battle_of(std::move(setup), parts_with([=](const CommandInput& in) {
            return std::vector<OrderGiven>{{target, {OrderKind::Take, place, 5.0f}, in.self.pose.position, 50.0f}};
        })).run_seconds(2.0);
    };
    CHECK_NOTHROW(run({1}, {1, 2, 0}));
    CHECK_THROWS_AS(run({2}, {1, 2, 0}), std::logic_error);
    CHECK_THROWS_AS(run({7}, {1, 2, 0}), std::logic_error);
    CHECK_THROWS_AS(run({1}, {std::nanf(""), 2, 0}), std::logic_error);
}
