#include "run.hpp"

#include <algorithm>
#include <cmath>
#include <memory>
#include <utility>

#include "callsign/loop/battle.hpp"

namespace scenarios {
namespace {

// Меняется только между шагами, поэтому читать можно из любого потока.
struct Stage {
    Scene scene;
    Pose subject;
};

class PuppetDecision final : public DecisionPart {
public:
    explicit PuppetDecision(std::unique_ptr<DecisionPart> inner) : inner_(std::move(inner)) {}
    Decision decide(const DecisionInput& input) const override {
        if (input.self.id == kSubject) return inner_->decide(input);
        Decision decision;
        decision.keep_current = input.activity.phase == ActionPhase::Running;
        decision.reason.text = "манекен";
        return decision;
    }

private:
    std::unique_ptr<DecisionPart> inner_;
};

class PuppetActions final : public Actions {
public:
    PuppetActions(std::unique_ptr<Actions> inner, std::shared_ptr<const Stage> stage)
        : inner_(std::move(inner)), stage_(std::move(stage)) {}
    ActionResult advance(const ActionInput& input) const override {
        if (input.self.id == kSubject) return inner_->advance(input);
        const Puppet& puppet = stage_->scene.puppets.at(input.self.id.value - 1);
        ActionResult result{puppet.pose(input.clock.seconds()), input.self.loadout, input.progress, {}, {}};
        if (puppet.fires(input.clock.tick)) {
            result.launches.push_back(
                {input.self.id, input.self.loadout.weapon, muzzle_position(result.pose), stage_->scene.aim_over(stage_->subject), 0.0f});
        }
        return result;
    }

private:
    std::unique_ptr<Actions> inner_;
    std::shared_ptr<const Stage> stage_;
};

class StagedBallistics final : public Ballistics {
public:
    StagedBallistics(std::unique_ptr<Ballistics> inner, std::shared_ptr<const Stage> stage)
        : inner_(std::move(inner)), stage_(std::move(stage)) {}
    BallisticsResult advance(const BallisticsInput& input) const override {
        BallisticsResult result = inner_->advance(input);
        for (Event& event : result.events) {
            auto* hit = std::get_if<Hit>(&event.body);
            if (!hit) continue;
            if (hit->target != kSubject) {
                hit->wound.severity = hit->wound.bleeding = 0.0f;
            } else if (event.cause && *event.cause != kSubject) {
                // Манекен целил выше, но боец успел встать под пулю. Она всё равно проходит рядом.
                const Vec3 over = top_position(stage_->subject) + Vec3{0.0f, 0.0f, kOverhead};
                event.body = NearMiss{kSubject, hit->weapon, over, hit->travel_direction, kOverhead};
            }
        }
        for (const InjectedEvent& injected : stage_->scene.injected) {
            if (injected.tick == input.clock.tick) result.events.push_back({std::nullopt, injected.body});
        }
        return result;
    }

private:
    std::unique_ptr<Ballistics> inner_;
    std::shared_ptr<const Stage> stage_;
};

Moment observe(const Battle& battle) {
    Moment m{battle.clock(), battle.bodies()[0], battle.minds()[0], {}, {}, std::nullopt};
    m.puppets.assign(battle.bodies().begin() + 1, battle.bodies().end());
    m.events.assign(battle.events().begin(), battle.events().end());
    for (const DecisionRecord& record : battle.decisions()) {
        if (record.fighter == kSubject) m.decision = record.decision;
    }
    return m;
}

}  // namespace

int Moment::shots() const {
    return static_cast<int>(std::count_if(events.begin(), events.end(), [](const Event& e) {
        return e.cause == kSubject && std::holds_alternative<ShotFired>(e.body);
    }));
}

int Moment::hits() const {
    return static_cast<int>(std::count_if(events.begin(), events.end(), [](const Event& e) {
        const auto* hit = std::get_if<Hit>(&e.body);
        return hit && e.cause == kSubject && hit->target != kSubject;
    }));
}

bool Moment::near_miss(float within_m) const {
    return std::any_of(events.begin(), events.end(), [&](const Event& e) {
        const auto* miss = std::get_if<NearMiss>(&e.body);
        return miss && miss->target == kSubject && miss->distance_m < within_m;
    });
}

const Explosion* Moment::own_explosion(WeaponId weapon) const {
    for (const Event& e : events) {
        const auto* explosion = std::get_if<Explosion>(&e.body);
        if (explosion && e.cause == kSubject && explosion->weapon == weapon) return explosion;
    }
    return nullptr;
}

const Moment& Run::at(double t) const {
    const auto tick = static_cast<std::size_t>(std::llround(std::max(t, 0.0) * kTicksPerSecond));
    return moments[std::min(tick, moments.size() - 1)];
}

double Run::mean_fear(double from, double to) const {
    const double count = sum(from, to, [](const Moment&) { return 1.0; });
    return sum(from, to, [](const Moment& m) { return static_cast<double>(m.mind.state.fear); }) / count;
}

int Run::shots(double from, double to) const {
    return static_cast<int>(sum(from, to, [](const Moment& m) { return m.shots(); }));
}

int Run::hits(double from, double to) const {
    return static_cast<int>(sum(from, to, [](const Moment& m) { return m.hits(); }));
}

Run play(Scene scene, const Catalog& catalog, const PartsFactory& make_parts) {
    auto stage = std::make_shared<Stage>(Stage{scene, scene.setup.fighters.front().pose});
    Parts parts = make_parts(scene.setup, catalog);
    parts.decision = std::make_unique<PuppetDecision>(std::move(parts.decision));
    parts.actions = std::make_unique<PuppetActions>(std::move(parts.actions), stage);
    parts.ballistics = std::make_unique<StagedBallistics>(std::move(parts.ballistics), stage);

    LoopSettings settings;
    settings.ticks_per_second = kTicksPerSecond;
    Battle battle(scene.setup, std::move(parts), catalog, settings);

    Run run;
    run.seed = scene.setup.seed;
    const auto ticks = static_cast<std::size_t>(std::llround(scene.seconds * kTicksPerSecond));
    run.moments.reserve(ticks + 1);
    run.moments.push_back(observe(battle));
    for (std::size_t i = 0; i < ticks; ++i) {
        battle.step();
        stage->subject = battle.bodies()[0].pose;
        run.moments.push_back(observe(battle));
    }
    battle.finish();
    run.scene = std::move(scene);
    return run;
}

}  // namespace scenarios
