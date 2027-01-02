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

TEST_CASE("врага у окопа больше нет: оборона запоминает, что отбила его, а если ушла сама, то нет") {
    struct Pressed final : SquadPart {
        bool leaves;
        explicit Pressed(bool l) : leaves(l) {}
        CommandResult command(const CommandInput& in) const override {
            SquadPlan plan = in.plan;
            if (in.self.id != in.squad.members.front()) return {plan, {}};
            plan.pressed_at = in.clock.tick < 40 ? in.clock.tick : -1;
            plan.leaving = leaves && plan.pressed_at < 0;
            return {plan, {}};
        }
    };
    const auto beaten = [](bool leaves) {
        Parts parts = parts_with(order_once);
        parts.squad = std::make_unique<Pressed>(leaves);
        Battle battle = battle_of(squad_of({at(0, stay), at(5, stay)}), std::move(parts));
        int count = 0;
        for (int i = 0; i < 100; ++i) {
            battle.step();
            for (const Event& event : battle.events()) {
                const auto* moment = std::get_if<LivedThrough>(&event.body);
                count += moment && moment->kind == MomentKind::TookPlace ? 1 : 0;
            }
        }
        return count;
    };
    CHECK(beaten(false) == 2);  // по разу на каждого
    CHECK(beaten(true) == 0);
}

// --- Приказы игрока ---

namespace {

// Командир только передаёт, что велел игрок, и каждому один раз за просьбу.
std::vector<OrderGiven> pass_on(const CommandInput& in) {
    std::vector<OrderGiven> orders;
    if (in.self.id != in.squad.members.front()) return orders;
    for (std::size_t i = 0; i < in.asked.size(); ++i) {
        const auto& [ask, at] = in.asked[i];
        if (at >= 0 && in.clock.tick - at < in.clock.ticks_per_second) orders.push_back({in.squad.members[i], {ask.kind, ask.place, 5.0f, ask.risk}, in.self.pose.position, 50.0f});
    }
    return orders;
}

// Берётся за приказ не сразу.
struct SlowToHeed final : StatePart {
    std::unique_ptr<StatePart> part = std::move(lively::make_parts().state);
    FighterState update(const StateInput& in) const override { return part->update(in); }
    float heed_s(const Character&, const FighterState&) const override { return 2.0f; }
};

PlayerAsked take_by(std::uint32_t id) { return {{id}, OrderKind::Take, {20, 20, 0}, RiskLimit::AtAnyCost}; }

}  // namespace

TEST_CASE("слова игрока доходят через командира: близкий слышит, дальний нет, прочим ничего не велено") {
    Battle battle = battle_of(squad_of({at(0, stay), at(10, stay), at(60, stay), at(20, stay)}), parts_with(pass_on));
    battle.ask(take_by(1));
    battle.ask(take_by(2));
    battle.run_seconds(3.0);
    CHECK(battle.minds()[1].order.kind == OrderKind::Take);
    CHECK(battle.minds()[1].order.risk == RiskLimit::AtAnyCost);
    CHECK(battle.minds()[2].order.kind == OrderKind::Hold);
    CHECK(battle.minds()[3].order.kind == OrderKind::Hold);
}

TEST_CASE("командир выбыл: передать слова игрока некому") {
    FighterSpec down = at(0, stay);
    down.state.condition = Condition::Dead;
    Battle battle = battle_of(squad_of({down, at(10, stay)}), parts_with(pass_on));
    battle.ask(take_by(1));
    battle.run_seconds(3.0);
    CHECK(battle.minds()[1].order.kind == OrderKind::Hold);
}

TEST_CASE("услышал, но берётся не сразу: до тех пор действует прежний приказ") {
    Parts parts = parts_with(pass_on);
    parts.state = std::make_unique<SlowToHeed>();
    Battle battle = battle_of(squad_of({at(0, stay), at(10, stay)}), std::move(parts));
    battle.ask(take_by(1));
    Tick heard = -1;
    for (int i = 0; i < 40 && heard < 0; ++i) {
        battle.step();
        for (const Event& event : battle.events()) {
            if (std::holds_alternative<OrderGiven>(event.body)) heard = battle.clock().tick + 1;
        }
    }
    REQUIRE(heard > 0);
    while (battle.clock().tick < heard + 39) battle.step();
    CHECK(battle.minds()[1].order.kind == OrderKind::Hold);
    battle.step();
    CHECK(battle.minds()[1].order.kind == OrderKind::Take);
}

TEST_CASE("негодный приказ игрока отвергается, и бой от этого не меняется") {
    BattleSetup setup = squad_of({at(0, stay), at(10, stay)});
    setup.fighters.push_back(at(20, stay));  // ни в одном отделении
    Battle battle = battle_of(setup, parts_with(pass_on)), same = battle_of(setup, parts_with(pass_on));
    PlayerAsked nowhere = take_by(1), scout = take_by(1), unknown = take_by(1);
    nowhere.place.x = std::nanf("");
    scout.kind = OrderKind::Scout;
    unknown.kind = static_cast<OrderKind>(77);
    for (const PlayerAsked& bad : {take_by(2), take_by(99), nowhere, scout, unknown}) CHECK_THROWS_AS(battle.ask(bad), std::invalid_argument);
    battle.run_seconds(2.0);
    same.run_seconds(2.0);
    CHECK(battle.digest() == same.digest());
}

TEST_CASE("те же слова игрока на тех же шагах дают тот же бой при любом числе потоков") {
    const auto played = [](unsigned threads, Tick when) {
        BattleSetup setup = lively::make_setup(40, 5);
        setup.squads.resize(1);
        for (std::uint32_t i = 0; i < 40; i += 2) setup.squads[0].members.push_back({i});
        Parts parts = lively::make_parts();
        parts.squad = std::make_unique<ScriptedSquad>(pass_on);
        LoopSettings settings;
        settings.threads = threads;
        Battle battle(std::move(setup), std::move(parts), lively::make_catalog(), settings);
        std::vector<std::uint64_t> result;
        for (Tick i = 0; i < 200; ++i) {
            if (i == when) for (const std::uint32_t id : {2u, 4u, 6u}) battle.ask(take_by(id));
            battle.step();
            result.push_back(battle.digest());
        }
        return result;
    };
    const auto expected = played(1, 50);
    for (const unsigned threads : {1u, 2u, 4u}) CHECK(played(threads, 50) == expected);
    CHECK(played(1, 51) != expected);
    CHECK(played(1, 500) != expected);
}
