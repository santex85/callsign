// Что цикл передаёт частям.
#include <atomic>
#include <vector>

#include "callsign/loop/battle.hpp"
#include "doctest/doctest.h"
#include "lively_parts.hpp"

using namespace callsign;

namespace {

FighterSpec at(float x, float y) {
    FighterSpec fighter;
    fighter.pose.position = {x, y, 0};
    return fighter;
}

struct ScriptedDecision final : DecisionPart {
    std::function<Decision(const DecisionInput&)> script;
    Decision decide(const DecisionInput& in) const override { return script(in); }
};

struct ScriptedActions final : Actions {
    std::function<ActionResult(const ActionInput&)> script;
    ActionResult advance(const ActionInput& in) const override { return script(in); }
};

struct ScriptedPerception final : Perception {
    std::function<void(const PerceptionInput&)> script;
    std::vector<Percept> observe(const PerceptionInput& in) const override {
        script(in);
        return {};
    }
};

struct Quiet final : Ballistics {
    BallisticsResult advance(const BallisticsInput& in) const override { return {in.previous, {}}; }
};

ActionResult unchanged(const ActionInput& in) { return {in.self.pose, in.self.loadout, in.progress, {}, {}}; }

struct Bench {
    Parts parts = lively::make_parts();
    ScriptedDecision* decision;
    ScriptedActions* actions;
    ScriptedPerception* perception;
    Bench() {
        auto d = std::make_unique<ScriptedDecision>();
        auto a = std::make_unique<ScriptedActions>();
        auto p = std::make_unique<ScriptedPerception>();
        decision = d.get();
        actions = a.get();
        perception = p.get();
        decision->script = [](const DecisionInput&) { return Decision{}; };
        actions->script = unchanged;
        perception->script = [](const PerceptionInput&) {};
        parts.decision = std::move(d);
        parts.actions = std::move(a);
        parts.perception = std::move(p);
        parts.ballistics = std::make_unique<Quiet>();
    }
    Battle battle(std::vector<FighterSpec> fighters) {
        BattleSetup setup;
        setup.fighters = std::move(fighters);
        return Battle(std::move(setup), std::move(parts), lively::make_catalog(), {});
    }
};

}  // namespace

TEST_CASE("зрение видит движение и вспышку чужого на следующем шаге, и только один шаг") {
    Bench bench;
    std::vector<Tick> flashes, moving;
    bench.actions->script = [](const ActionInput& in) {
        ActionResult result = unchanged(in);
        if (in.self.id.value == 1 && in.clock.tick == 5) {
            result.pose.position.x += 0.2f;
            result.events.push_back(ShotFired{});
        }
        return result;
    };
    bench.perception->script = [&](const PerceptionInput& in) {
        if (in.self.id.value != 0) return;
        const Body& other = in.world.bodies[1];
        if (other.fired) flashes.push_back(in.clock.tick);
        if (length(other.velocity) > 0.0f) {
            moving.push_back(in.clock.tick);
            CHECK(other.velocity.x == doctest::Approx(4.0));
        }
    };
    bench.battle({at(0, 0), at(10, 0)}).run_seconds(1.0);
    CHECK(flashes == std::vector<Tick>{6});
    CHECK(moving == std::vector<Tick>{6});
}

TEST_CASE("боец не слышит своих шагов и выстрелов, сосед слышит; свой взрыв слышат оба") {
    Bench bench;
    int own = 0, neighbour = 0;
    SoundKind kind = SoundKind::Footsteps;
    bench.actions->script = [&](const ActionInput& in) {
        ActionResult result = unchanged(in);
        if (in.self.id.value == 0) result.events.push_back(Sound{kind, in.self.pose.position, 30.0f});
        return result;
    };
    bench.perception->script = [&](const PerceptionInput& in) {
        (in.self.id.value == 0 ? own : neighbour) += static_cast<int>(in.sounds.size());
    };
    SUBCASE("шаги") {
        bench.battle({at(0, 0), at(10, 0)}).run_seconds(1.0);
        CHECK(own == 0);
        CHECK(neighbour == 19);
    }
    SUBCASE("взрыв") {
        kind = SoundKind::Explosion;
        bench.battle({at(0, 0), at(10, 0)}).run_seconds(1.0);
        CHECK(own == 19);
        CHECK(neighbour == 19);
    }
}

TEST_CASE("поиску укрытий передают, откуда боец смотрит и что он знает") {
    struct Asked final : Navigation {
        CoverQuery* last;
        float* familiar_radius;
        std::optional<std::vector<Vec3>> find_path(const PathQuery&) const override { return std::nullopt; }
        std::vector<CoverSpot> find_cover(const CoverQuery& query) const override {
            *last = query;
            *familiar_radius = query.familiar.empty() ? 0.0f : query.familiar[0].radius_m;
            return {};
        }
    };
    struct Remembers final : KnowledgePart {
        KnowledgeResult update(const KnowledgeInput& in) const override { return {in.previous, false}; }
    };
    CoverQuery last;
    float radius = 0.0f;
    Bench bench;
    auto asked = std::make_unique<Asked>();
    asked->last = &last;
    asked->familiar_radius = &radius;
    bench.parts.navigation = std::move(asked);
    bench.parts.knowledge = std::make_unique<Remembers>();
    FighterSpec fighter = at(3, 4);
    fighter.knowledge.threats.emplace_back();
    fighter.knowledge.familiar.push_back({{3, 4, 0}, 7.0f});
    bench.battle({fighter}).step();
    CHECK(last.eye == eye_position(lively::make_catalog().body, fighter.pose));
    CHECK(radius == 7.0f);
}

TEST_CASE("законченное и неудачное дело не заставляют думать каждый шаг") {
    Bench bench;
    int decisions = 0;
    SUBCASE("дело закончено, решение всё время «продолжать»") {
        bench.decision->script = [&](const DecisionInput&) {
            Decision decision;
            decision.keep_current = ++decisions > 1;
            return decision;
        };
        bench.actions->script = [](const ActionInput& in) {
            ActionResult result = unchanged(in);
            result.progress.phase = ActionPhase::Done;
            return result;
        };
        bench.battle({at(0, 0)}).run_seconds(10.0);
        CHECK(decisions <= 12);  // раз в секунду, плюс начало
        CHECK(decisions >= 10);
    }
    SUBCASE("действие каждый раз сразу не удаётся") {
        bench.decision->script = [&](const DecisionInput&) {
            ++decisions;
            return Decision{};
        };
        bench.actions->script = [](const ActionInput& in) {
            ActionResult result = unchanged(in);
            result.progress.phase = ActionPhase::Failed;
            return result;
        };
        bench.battle({at(0, 0)}).run_seconds(10.0);
        CHECK(decisions <= 12);
        CHECK(decisions >= 10);
    }
    SUBCASE("действие каждый раз удаётся за один шаг: не чаще, чем под огнём") {
        bench.decision->script = [&](const DecisionInput&) {
            ++decisions;
            return Decision{};
        };
        bench.actions->script = [](const ActionInput& in) {
            ActionResult result = unchanged(in);
            result.progress.phase = ActionPhase::Done;
            return result;
        };
        bench.battle({at(0, 0)}).run_seconds(10.0);
        CHECK(decisions <= 61);  // 5 раз в секунду плюс обычная очередь
        CHECK(decisions >= 45);
    }
}

TEST_CASE("закончил долгое дело: решает на следующем же шаге") {
    Bench bench;
    std::vector<Tick> decided;
    bench.decision->script = [&](const DecisionInput& in) {
        decided.push_back(in.clock.tick);
        return Decision{};
    };
    for (const ActionPhase ending : {ActionPhase::Done, ActionPhase::Failed}) {
        decided.clear();
        Bench fresh;
        fresh.decision->script = bench.decision->script;
        fresh.actions->script = [ending](const ActionInput& in) {
            ActionResult result = unchanged(in);
            if (in.clock.tick == 9) result.progress.phase = ending;
            return result;
        };
        fresh.battle({at(0, 0)}).run_seconds(0.6);
        CHECK(decided == std::vector<Tick>{1, 10});
    }
}

TEST_CASE("новое действие узнаёт, что оно прервало прежнее") {
    Bench bench;
    std::vector<Tick> interrupted_at;
    bench.decision->script = [](const DecisionInput& in) {
        Decision decision;
        decision.action.kind = in.clock.tick == 1 ? ActionKind::Peek : ActionKind::Reload;
        return decision;
    };
    bench.actions->script = [&](const ActionInput& in) {
        if (in.interrupted) {
            interrupted_at.push_back(in.clock.tick);
            CHECK(in.interrupted->phase == ActionPhase::Interrupted);
            CHECK(in.interrupted->action.kind == (in.clock.tick == 20 ? ActionKind::Peek : ActionKind::Reload));
            CHECK(in.progress.action.kind == ActionKind::Reload);
        }
        return unchanged(in);
    };
    bench.battle({at(0, 0)}).run_seconds(2.0);
    CHECK(interrupted_at == std::vector<Tick>{20, 40});
}

TEST_CASE("причина поступка видна в любом кадре, а не только в кадре решения") {
    Bench bench;
    bench.decision->script = [](const DecisionInput& in) {
        Decision decision;
        decision.reason.text = "решил на шаге " + std::to_string(in.clock.tick);
        return decision;
    };
    Battle battle = bench.battle({at(0, 0)});
    CHECK(battle.minds()[0].decided_at == -1);
    battle.run_seconds(0.5);
    CHECK(battle.decisions().empty());
    CHECK(battle.minds()[0].decided_at == 1);
    CHECK(battle.minds()[0].reason.text == "решил на шаге 1");
}

TEST_CASE("упавший лежит, не торчит из укрытия и не движется") {
    struct Falls final : StatePart {
        FighterState update(const StateInput& in) const override {
            FighterState state = in.previous;
            if (in.clock.tick == 5) state.condition = Condition::Incapacitated;
            return state;
        }
    };
    Bench bench;
    bench.parts.state = std::make_unique<Falls>();
    bench.actions->script = [](const ActionInput& in) {
        ActionResult result = unchanged(in);
        result.pose.position.x += 0.1f;
        result.pose.exposed = true;
        return result;
    };
    Battle battle = bench.battle({at(0, 0)});
    battle.run_seconds(1.0);
    const Body& body = battle.bodies()[0];
    CHECK(body.pose.stance == Stance::Prone);
    CHECK_FALSE(body.pose.exposed);
    CHECK(body.velocity == Vec3{});
    CHECK(body.pose.position.x == doctest::Approx(0.4));
    CHECK(battle.minds()[0].activity.phase == ActionPhase::Interrupted);
}
