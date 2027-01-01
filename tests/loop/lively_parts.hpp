#pragma once

#include <cmath>
#include <functional>
#include <memory>
#include <utility>

#include "callsign/contracts/parts.hpp"

// Учебные части для проверки цикла. Поведение бессмысленное, зато задействованы все пути:
// случайность, зрение, звук, память, страх, бег, стрельба, снаряды, раны и смерть.
// Бойцами игры это не является.
namespace lively {

using namespace callsign;

struct Terrain final : callsign::Terrain {
    bool contains(Vec2) const override { return true; }
    float height_at(Vec2) const override { return 0.0f; }
    VisibilityAnswer visibility(const VisibilityQuery&) const override { return {}; }
    bool has_overhead_cover(Vec3) const override { return false; }
};

struct Navigation final : callsign::Navigation {
    std::optional<std::vector<Vec3>> find_path(const PathQuery& query) const override { return std::vector{query.to}; }
    std::vector<CoverSpot> find_cover(const CoverQuery& query) const override {
        CoverSpot spot;
        spot.position = query.from + query.threats.front().direction * -3.0f;
        return {spot};
    }
};

struct Perception final : callsign::Perception {
    std::vector<Percept> observe(const PerceptionInput& in) const override {
        std::vector<Percept> result;
        Random random = in.random;
        in.world.nearby.for_each_near(ground(in.self.pose.position), 40.0f, [&](FighterId id) {
            const Body& other = in.world.bodies[id.value];
            if (id == in.self.id || other.side == in.self.side || !random.chance(0.3f)) return;
            const Vec3 error{random.between(-2, 2), random.between(-2, 2), 0};
            result.push_back(SeenFighter{id, other.side, other.pose.position + error, 2.0f, other.pose.stance, false});
        });
        for (const Sound& sound : in.sounds) {
            result.push_back(HeardSound{sound.kind, sound.origin - in.self.pose.position, random.unit(), {}});
        }
        return result;
    }
};

struct Knowledge final : KnowledgePart {
    KnowledgeResult update(const KnowledgeInput& in) const override {
        KnowledgeResult result{in.previous, false};
        auto& known = result.knowledge;
        for (const Percept& percept : in.percepts) {
            const auto* seen = std::get_if<SeenFighter>(&percept);
            if (!seen) continue;
            known.contacts.push_back({known.next_contact_id++, seen->subject, seen->side, seen->position, 2.0f, 1.0f, in.clock.tick});
        }
        std::erase_if(known.contacts, [&](const Contact& c) { return in.clock.tick - c.last_noticed > 20; });
        known.threats.clear();
        if (!known.contacts.empty()) {
            Threat threat;
            threat.direction = known.contacts.back().last_position - in.self.position;
            threat.source = known.contacts.back().last_position;
            known.threats.push_back(threat);
        }
        return result;
    }
};

struct State final : StatePart {
    FighterState update(const StateInput& in) const override {
        FighterState state = in.previous;
        Random random = in.random;
        state.fear = state.fear * 0.97f + 0.01f * random.unit();
        for (const EventBody& event : in.own_events) {
            if (const auto* hit = std::get_if<Hit>(&event)) state.wounds.push_back(hit->wound);
            state.fear += 0.1f;
        }
        for (const Wound& wound : state.wounds) state.blood_loss += wound.bleeding * 0.001f;
        if (state.blood_loss > 0.5f) state.condition = Condition::Incapacitated;
        if (state.blood_loss > 0.8f) state.condition = Condition::Dead;
        return state;
    }
};

struct Decision final : DecisionPart {
    callsign::Decision decide(const DecisionInput& in) const override {
        callsign::Decision result;
        Random random = in.random;
        result.reason.text = "проверка";
        if (!in.covers.empty() && random.chance(in.state.fear)) {
            result.action = {ActionKind::MoveTo, in.covers.front().position, Stance::Prone};
        } else if (!in.knowledge.contacts.empty()) {
            result.action = {ActionKind::Shoot, in.knowledge.contacts.back().last_position, Stance::Crouching};
        } else {
            const Vec3 step{random.between(-5, 5), random.between(-5, 5), 0};
            result.action = {ActionKind::MoveTo, in.self.pose.position + step, Stance::Standing};
        }
        result.score = random.unit();
        result.rejected.push_back({{}, 0.0f, {"не сейчас", {{Argument::Threat, in.state.fear}}}});
        return result;
    }
};

struct Actions final : callsign::Actions {
    ActionResult advance(const ActionInput& in) const override {
        ActionResult result{in.self.pose, in.self.loadout, in.progress, {}, {}};
        Random random = in.random;
        result.progress.elapsed_s += in.clock.dt();
        if (in.progress.action.kind == ActionKind::MoveTo) {
            result.pose.position = result.pose.position + (in.progress.action.target - in.self.pose.position) * 0.1f;
            result.events.push_back(Sound{SoundKind::Footsteps, result.pose.position, 15.0f});
        } else if (in.progress.action.kind == ActionKind::Shoot && random.chance(0.3f)) {
            result.launches.push_back({{}, {0}, in.self.pose.position, in.progress.action.target, 0.02f});
            result.events.push_back(ShotFired{{0}, in.self.pose.position});
            result.events.push_back(Sound{SoundKind::Shot, in.self.pose.position, 60.0f});
        }
        if (result.progress.elapsed_s > 1.0f) result.progress.phase = ActionPhase::Done;
        return result;
    }
};

struct Ballistics final : callsign::Ballistics {
    BallisticsResult advance(const BallisticsInput& in) const override {
        BallisticsResult result;
        result.projectiles.next_id = in.previous.next_id;
        auto flying = in.previous.flying;
        for (const Launch& launch : in.launches) {
            flying.push_back({result.projectiles.next_id++, launch.shooter, launch.weapon, launch.muzzle,
                              launch.aim_point - launch.muzzle, 0.0f});
        }
        for (Projectile& p : flying) {
            Random random = in.random.stream(RandomUse::Ballistics, p.id);
            p.position = p.position + p.velocity * 0.25f;
            p.age_s += in.clock.dt();
            in.world.nearby.for_each_near(ground(p.position), 2.0f, [&](FighterId id) {
                if (p.shooter == id) return;
                if (random.chance(0.2f)) {
                    const Wound wound{BodyRegion::Leg, random.unit(), random.unit()};
                    result.events.push_back({p.shooter, Hit{id, p.weapon, p.velocity, wound}});
                } else {
                    result.events.push_back({p.shooter, NearMiss{id, p.weapon, p.position, p.velocity, 1.0f}});
                }
            });
            if (p.age_s < 0.25f) result.projectiles.flying.push_back(p);
        }
        return result;
    }
};

struct Journal final : callsign::Journal {
    std::function<void(const Frame&)> on_frame;
    int* finished = nullptr;
    void begin(const BattleSetup&, const Catalog&) override {}
    void record(const Frame& frame) override {
        if (on_frame) on_frame(frame);
    }
    void finish() override {
        if (finished) ++*finished;
    }
};

inline Parts make_parts() {
    Parts parts;
    parts.terrain = std::make_unique<Terrain>();
    parts.navigation = std::make_unique<Navigation>();
    parts.perception = std::make_unique<Perception>();
    parts.knowledge = std::make_unique<Knowledge>();
    parts.state = std::make_unique<State>();
    parts.decision = std::make_unique<Decision>();
    parts.actions = std::make_unique<Actions>();
    parts.ballistics = std::make_unique<Ballistics>();
    parts.journal = std::make_unique<Journal>();
    return parts;
}

// Размеры тела для проверок цикла. Это не числа игры: те лежат в data/common/body.toml.
inline Catalog make_catalog() {
    Catalog catalog;
    // У каждой позы свои числа, чтобы перепутанная поза была заметна.
    float eye = 0.5f;
    for (const Stance stance : {Stance::Prone, Stance::Crouching, Stance::Standing}) {
        for (const bool exposed : {false, true}) {
            catalog.body.set(stance, exposed, {eye, eye - 0.125f, eye + 0.125f, 0.25f, 0.25f});
            eye += 0.25f;
        }
    }
    return catalog;
}

inline BattleSetup make_setup(std::uint32_t count, std::uint64_t seed) {
    BattleSetup setup;
    setup.seed = seed;
    setup.map = make_flat_map(100.0f, 100.0f);
    Random random(seed, 99);
    for (std::uint32_t i = 0; i < count; ++i) {
        FighterSpec fighter;
        fighter.side = i % 2 == 0 ? Side::Ours : Side::Theirs;
        fighter.pose.position = {random.between(0, 100), random.between(0, 100), 0};
        setup.fighters.push_back(fighter);
    }
    return setup;
}

}  // namespace lively
