#include "timed_parts.hpp"

#include <chrono>
#include <memory>
#include <string_view>
#include <typeinfo>
#include <utility>

namespace callsign::scale {
namespace {

class Stopwatch {
public:
    Stopwatch(PartTimes& times, Timed part) : times_(times), part_(part) {}
    ~Stopwatch() {
        times_.add(part_, std::chrono::duration_cast<std::chrono::nanoseconds>(Time::now() - start_).count());
    }
    Stopwatch(const Stopwatch&) = delete;
    Stopwatch& operator=(const Stopwatch&) = delete;

private:
    using Time = std::chrono::steady_clock;
    PartTimes& times_;
    Timed part_;
    Time::time_point start_ = Time::now();
};

// Обёртка передаёт дальше каждый метод части, и те, у кого в parts.hpp есть ответ по умолчанию.
// Компилятор о пропущенном не скажет, а бой пойдёт иначе.
template <class Part>
struct Wrapped : Part {
    Wrapped(std::unique_ptr<Part> part, PartTimes& t) : inner(std::move(part)), times(t) {}
    std::unique_ptr<Part> inner;
    PartTimes& times;
};

struct TimedPerception final : Wrapped<Perception> {
    using Wrapped::Wrapped;
    std::vector<Percept> observe(const PerceptionInput& input) const override {
        const Stopwatch watch(times, Timed::Perception);
        return inner->observe(input);
    }
};
struct TimedKnowledge final : Wrapped<KnowledgePart> {
    using Wrapped::Wrapped;
    KnowledgeResult update(const KnowledgeInput& input) const override {
        const Stopwatch watch(times, Timed::Knowledge);
        return inner->update(input);
    }
};
struct TimedState final : Wrapped<StatePart> {
    using Wrapped::Wrapped;
    FighterState update(const StateInput& input) const override {
        const Stopwatch watch(times, Timed::State);
        return inner->update(input);
    }
};
// Действия держат ссылку на настоящую навигацию, созданную при сборке. Обёртку видит только цикл.
struct TimedNavigation final : Wrapped<Navigation> {
    using Wrapped::Wrapped;
    std::optional<std::vector<Vec3>> find_path(const PathQuery& query) const override { return inner->find_path(query); }
    std::optional<std::vector<Vec3>> find_path_start(const PathQuery& query) const override { return inner->find_path_start(query); }
    std::vector<CoverSpot> find_cover(const CoverQuery& query) const override {
        const Stopwatch watch(times, Timed::Cover);
        times.count_cover_search(query.threats.size());
        return inner->find_cover(query);
    }
};
struct TimedDecision final : Wrapped<DecisionPart> {
    using Wrapped::Wrapped;
    Decision decide(const DecisionInput& input) const override {
        const Stopwatch watch(times, Timed::Decision);
        return inner->decide(input);
    }
};
struct TimedActions final : Wrapped<Actions> {
    using Wrapped::Wrapped;
    ActionResult advance(const ActionInput& input) const override {
        const Stopwatch watch(times, Timed::Actions);
        return inner->advance(input);
    }
    PathNeed path_need(const ActionInput& input) const override { return inner->path_need(input); }
};
struct TimedBallistics final : Wrapped<Ballistics> {
    using Wrapped::Wrapped;
    BallisticsResult advance(const BallisticsInput& input) const override {
        const Stopwatch watch(times, Timed::Ballistics);
        return inner->advance(input);
    }
};
struct TimedJournal final : Wrapped<Journal> {
    using Wrapped::Wrapped;
    void begin(const BattleSetup& setup, const Catalog& catalog) override { inner->begin(setup, catalog); }
    void record(const Frame& frame) override {
        const Stopwatch watch(times, Timed::Journal);
        inner->record(frame);
    }
    void finish() override { inner->finish(); }
};

class Volleys final : public Ballistics {
public:
    Volleys(std::unique_ptr<Ballistics> inner, WeaponId weapon) : inner_(std::move(inner)), weapon_(weapon) {}
    BallisticsResult advance(const BallisticsInput& input) const override {
        if (input.clock.tick % (2 * input.clock.ticks_per_second) != 0) return inner_->advance(input);
        std::vector<Launch> launches(input.launches.begin(), input.launches.end());
        for (const Body& target : input.world.bodies) {
            if (target.condition != Condition::Active) continue;
            const float front = target.side == Side::Ours ? 1.0f : -1.0f;
            const Vec3 beside = target.pose.position + Vec3{1.0f, 0.0f, 1.0f};
            launches.push_back({std::nullopt, weapon_, beside + Vec3{0.0f, 3.0f * front, 4.0f}, beside});
        }
        return inner_->advance({input.clock, input.random, input.world, input.previous, launches});
    }

private:
    std::unique_ptr<Ballistics> inner_;
    WeaponId weapon_;
};

class NobodyFalls final : public Ballistics {
public:
    explicit NobodyFalls(std::unique_ptr<Ballistics> inner) : inner_(std::move(inner)) {}
    BallisticsResult advance(const BallisticsInput& input) const override {
        BallisticsResult result = inner_->advance(input);
        for (Event& event : result.events) {
            const auto* hit = std::get_if<Hit>(&event.body);
            if (!hit) continue;
            const Vec3 place = input.world.bodies[hit->target.value].pose.position;
            event.body = NearMiss{hit->target, hit->weapon, place, hit->travel_direction, 0.0f};
        }
        return result;
    }

private:
    std::unique_ptr<Ballistics> inner_;
};

template <class T>
bool is_stub(const T& part) {
    // Имя класса в записи компилятора: длина и само имя.
    return std::string_view(typeid(part).name()).find("4Stub") != std::string_view::npos;
}

}  // namespace

std::array<double, timed_count> PartTimes::take_ms() {
    std::array<double, timed_count> ms{};
    for (std::size_t i = 0; i < timed_count; ++i) {
        ms[i] = static_cast<double>(slots_[i].ns.exchange(0, std::memory_order_relaxed)) / 1e6;
    }
    return ms;
}

Parts with_timers(Parts parts, PartTimes& times) {
    parts.navigation = std::make_unique<TimedNavigation>(std::move(parts.navigation), times);
    parts.perception = std::make_unique<TimedPerception>(std::move(parts.perception), times);
    parts.knowledge = std::make_unique<TimedKnowledge>(std::move(parts.knowledge), times);
    parts.state = std::make_unique<TimedState>(std::move(parts.state), times);
    parts.decision = std::make_unique<TimedDecision>(std::move(parts.decision), times);
    parts.actions = std::make_unique<TimedActions>(std::move(parts.actions), times);
    parts.ballistics = std::make_unique<TimedBallistics>(std::move(parts.ballistics), times);
    parts.journal = std::make_unique<TimedJournal>(std::move(parts.journal), times);
    return parts;
}

Parts with_volleys(Parts parts, WeaponId weapon) {
    parts.ballistics = std::make_unique<Volleys>(std::move(parts.ballistics), weapon);
    return parts;
}

Parts without_losses(Parts parts) {
    parts.ballistics = std::make_unique<NobodyFalls>(std::move(parts.ballistics));
    return parts;
}

std::vector<std::string> stub_names(const Parts& parts) {
    std::vector<std::string> names;
    const auto check = [&](const auto& part, const char* name) {
        if (is_stub(*part)) names.emplace_back(name);
    };
    check(parts.terrain, "земля");
    check(parts.perception, "зрение и слух");
    check(parts.knowledge, "память");
    check(parts.state, "состояние");
    check(parts.navigation, "путь и укрытия");
    check(parts.decision, "решение");
    check(parts.actions, "действия");
    check(parts.ballistics, "пули и взрывы");
    return names;
}

}  // namespace callsign::scale
