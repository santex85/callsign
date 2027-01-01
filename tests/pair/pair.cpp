#include "pair.hpp"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <functional>
#include <future>
#include <memory>
#include <thread>
#include <utility>
#include <variant>

#include "callsign/app/assemble.hpp"
#include "callsign/loop/battle.hpp"

namespace pair {
namespace {

using namespace scenarios;

constexpr Trench kTrench{30.0f, 20.0f, 70.0f, 21.0f};
constexpr float kLeftX = 47.5f;
constexpr float kApart = 5.0f;     // дальше, чем пуля, летящая мимо соседа, считается близкой
constexpr float kEnemyY = 82.0f;
constexpr double kBurstEvery = 1.0;
constexpr float kSomeExperience = 0.5f;  // «обстрелян» из fighters.toml

bool is_puppet(FighterId id) { return id.value >= 2; }

Pose post(std::size_t i) {
    return pose_at({kLeftX + kApart * static_cast<float>(i), 20.5f, kTrench.floor}, Stance::Standing, true, kNorth);
}

Vec3 aim_over_post(std::size_t i) { return top_position(post(i)) + Vec3{0.0f, 0.0f, kOverhead}; }

class DuoDecision final : public DecisionPart {
public:
    explicit DuoDecision(std::unique_ptr<DecisionPart> inner) : inner_(std::move(inner)) {}
    Decision decide(const DecisionInput& input) const override {
        if (!is_puppet(input.self.id)) return inner_->decide(input);
        Decision decision;
        decision.keep_current = input.activity.phase == ActionPhase::Running;
        decision.reason.text = "манекен, стреляет по расписанию";
        decision.rejected.push_back({{}, 0.0f, {"манекен не выбирает", {}}});
        return decision;
    }

private:
    std::unique_ptr<DecisionPart> inner_;
};

class DuoActions final : public Actions {
public:
    explicit DuoActions(std::unique_ptr<Actions> inner) : inner_(std::move(inner)) {}
    PathNeed path_need(const ActionInput& input) const override {
        return is_puppet(input.self.id) ? PathNeed::None : inner_->path_need(input);
    }
    ActionResult advance(const ActionInput& input) const override {
        if (!is_puppet(input.self.id)) return inner_->advance(input);
        ActionResult result{input.self.pose, input.self.loadout, input.progress, {}, {}};
        if (fires_(input.clock.tick)) {
            result.launches.push_back({input.self.id, input.self.loadout.weapon, muzzle_position(result.pose),
                                       aim_over_post(input.self.id.value - 2), 0.0f});
        }
        return result;
    }

private:
    std::unique_ptr<Actions> inner_;
    std::function<bool(Tick)> fires_ = bursts(kQuiet, kCeaseFire, kBurstEvery);
};

// Манекены не падают, а их пули не ранят: иначе один из пары выбыл бы случайно и сравнивать стало бы нечего.
class DuoBallistics final : public Ballistics {
public:
    explicit DuoBallistics(std::unique_ptr<Ballistics> inner) : inner_(std::move(inner)) {}
    BallisticsResult advance(const BallisticsInput& input) const override {
        BallisticsResult result = inner_->advance(input);
        for (Event& event : result.events) {
            auto* hit = std::get_if<Hit>(&event.body);
            if (!hit) continue;
            if (is_puppet(hit->target)) {
                hit->wound.severity = hit->wound.bleeding = 0.0f;
            } else if (event.cause && is_puppet(*event.cause)) {
                const Vec3 over = top_position(input.world.bodies[hit->target.value].pose) + Vec3{0.0f, 0.0f, kOverhead};
                event.body = NearMiss{hit->target, hit->weapon, over, hit->travel_direction, kOverhead};
            }
        }
        return result;
    }

private:
    std::unique_ptr<Ballistics> inner_;
};

Habits habits(const std::vector<Look>& looks) {
    constexpr double step = 1.0 / kTicksPerSecond;
    Habits h;
    double quiet_steps = 0.0;
    double looked = kEnd;
    for (std::size_t n = 0; n < looks.size(); ++n) {
        const Look& look = looks[n];
        const double t = static_cast<double>(n + 1) * step;
        h.seconds[static_cast<std::size_t>(look.doing)] += step;
        if (t < kQuiet) continue;
        h.shots += look.shots;
        if (t < kCeaseFire) {
            if (!look.covered) h.exposed_under_fire_s += step;
            continue;
        }
        if (!look.covered) {
            h.exposed_after_s += step;
            looked = std::min(looked, t);
        }
        h.suppression_after += look.suppression;
        h.fear_after += look.fear;
        quiet_steps += 1.0;
    }
    h.hidden_after_s = looked - kCeaseFire;
    h.suppression_after /= quiet_steps;
    h.fear_after /= quiet_steps;
    return h;
}

std::array<double, kArguments> shoot_arguments(const std::vector<Decision>& decisions) {
    std::array<double, kArguments> mean{};
    double count = 0.0;
    const auto add = [&](const Action& action, const Reason& reason) {
        if (action.kind != ActionKind::Shoot) return;
        for (const WeighedArgument& each : reason.arguments) mean[static_cast<std::size_t>(each.argument)] += static_cast<double>(each.weight);
        count += 1.0;
    };
    for (const Decision& decision : decisions) {
        if (!decision.keep_current) add(decision.action, decision.reason);
        for (const RejectedOption& option : decision.rejected) add(option.action, option.reason);
    }
    for (double& value : mean) value /= std::max(count, 1.0);
    return mean;
}

}  // namespace

Scene make_duo(const Duo& duo, std::uint64_t seed) {
    const Arsenal arsenal = find_arsenal(game_catalog());
    Scene scene = make_scene(duo.names[0], arsenal, seed);
    scene.seconds = kEnd;
    scene.setup.fighters.push_back(make_scene(duo.names[1], arsenal, seed).subject());
    scene.dig(kTrench);
    scene.knows(kTrench);
    // Обоих стрелков оба уже видят. Зрение случайно, и без этого различие могло бы выйти от него.
    Knowledge known = scene.subject().knowledge;
    for (std::size_t i = 0; i < 2; ++i) {
        const Pose pose = pose_at({post(i).position.x, kEnemyY, 0.0f}, Stance::Crouching, true, kSouth);
        scene.add_puppet({[pose](double) { return pose; }});
        Contact contact;
        contact.id = known.next_contact_id++;
        contact.subject = FighterId{static_cast<std::uint32_t>(i + 2)};
        contact.side = Side::Theirs;
        contact.last_position = pose.position;
        contact.position_error_m = 1.0f;
        contact.confidence = 1.0f;
        known.contacts.push_back(contact);
    }
    for (std::size_t i = 0; i < 2; ++i) {
        FighterSpec& fighter = scene.setup.fighters[i];
        fighter.knowledge = known;
        fighter.pose = post(i);
        fighter.order = {OrderKind::Hold, fighter.pose.position, 5.0f, RiskLimit::Normal};
        if (duo.same_experience) fighter.state.experience = kSomeExperience;
    }
    return scene;
}

Outcome play(const Duo& duo, std::uint64_t seed, const std::filesystem::path& record_file) {
    const Scene scene = make_duo(duo, seed);
    const Catalog& catalog = game_catalog();
    Parts parts = assemble_parts({scene.setup.map, catalog, CALLSIGN_DATA_DIR, record_file});
    parts.decision = std::make_unique<DuoDecision>(std::move(parts.decision));
    parts.actions = std::make_unique<DuoActions>(std::move(parts.actions));
    parts.ballistics = std::make_unique<DuoBallistics>(std::move(parts.ballistics));
    LoopSettings settings;
    settings.ticks_per_second = kTicksPerSecond;
    settings.threads = 1;
    Battle battle(scene.setup, std::move(parts), catalog, settings);

    Outcome outcome;
    const auto ticks = static_cast<int>(std::lround(scene.seconds * kTicksPerSecond));
    for (int tick = 0; tick < ticks; ++tick) {
        battle.step();
        for (std::size_t i = 0; i < 2; ++i) {
            const Mind& mind = battle.minds()[i];
            Look look;
            look.covered = scene.covered(battle.bodies()[i].pose);
            look.fear = mind.state.fear;
            look.suppression = mind.state.suppression;
            look.doing = mind.activity.phase == ActionPhase::Running ? mind.activity.action.kind : ActionKind::Wait;
            for (const Event& event : battle.events()) {
                if (event.cause && event.cause->value == i && std::holds_alternative<ShotFired>(event.body)) ++look.shots;
                const auto* miss = std::get_if<NearMiss>(&event.body);
                if (miss && miss->target.value == i) ++look.near_misses;
            }
            outcome.people[i].push_back(look);
        }
        for (const DecisionRecord& record : battle.decisions()) {
            if (is_puppet(record.fighter) || battle.clock().seconds() < kCeaseFire) continue;
            outcome.after[record.fighter.value].push_back(record.decision);
        }
        for (const Event& event : battle.events()) {
            if (event.cause && is_puppet(*event.cause) && std::holds_alternative<ShotFired>(event.body)) {
                outcome.incoming[event.cause->value - 2].push_back(battle.clock().tick);
            }
        }
    }
    outcome.digest = battle.digest();
    battle.finish();
    return outcome;
}

Comparison compare(const Duo& duo, int battles) {
    std::vector<Comparison> parts(static_cast<std::size_t>(battles));
    std::atomic<std::size_t> next{0};
    const auto work = [&] {
        for (std::size_t n = next++; n < parts.size(); n = next++) {
            // Зерно у каждого боя своё: с общим на обе перестановки разница двойников вышла бы нулевой сама собой.
            const bool swapped = n % 2 == 1;
            Duo placed = duo;
            if (swapped) std::swap(placed.names[0], placed.names[1]);
            const Outcome outcome = play(placed, n + 1);
            for (std::size_t i = 0; i < 2; ++i) {
                const std::size_t place = swapped ? 1 - i : i;
                parts[n].people[i] = habits(outcome.people[place]);
                parts[n].people[i].shoot_arguments = shoot_arguments(outcome.after[place]);
            }
        }
    };
    {
        std::vector<std::future<void>> workers;
        for (unsigned i = 0; i < std::max(1u, std::thread::hardware_concurrency()); ++i) {
            workers.push_back(std::async(std::launch::async, work));
        }
        for (std::future<void>& worker : workers) worker.get();  // ошибка из потока придёт сюда
    }
    Comparison mean;
    const double share = 1.0 / battles;
    for (const Comparison& part : parts) {
        mean.within_battle += part.difference() * share;
        for (std::size_t i = 0; i < 2; ++i) {
            Habits& to = mean.people[i];
            const Habits& from = part.people[i];
            for (std::size_t k = 0; k < kKinds; ++k) to.seconds[k] += from.seconds[k] * share;
            for (std::size_t k = 0; k < kArguments; ++k) to.shoot_arguments[k] += from.shoot_arguments[k] * share;
            to.exposed_under_fire_s += from.exposed_under_fire_s * share;
            to.exposed_after_s += from.exposed_after_s * share;
            to.shots += from.shots * share;
            to.hidden_after_s += from.hidden_after_s * share;
            to.suppression_after += from.suppression_after * share;
            to.fear_after += from.fear_after * share;
        }
    }
    return mean;
}

double Comparison::difference() const {
    double apart = 0.0;
    for (std::size_t k = 0; k < kKinds; ++k) apart += std::abs(people[0].seconds[k] - people[1].seconds[k]);
    return apart / 2.0 / kEnd;
}

}  // namespace pair
