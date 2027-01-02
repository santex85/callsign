#include "callsign/loop/battle.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <limits>
#include <map>
#include <mutex>
#include <set>
#include <stdexcept>

#include "doctest/doctest.h"
#include "lively_parts.hpp"

using namespace callsign;

namespace {

LoopSettings with_threads(unsigned threads) {
    LoopSettings settings;
    settings.threads = threads;
    return settings;
}

// Отпечаток после каждого шага: расхождение видно там, где началось.
std::vector<std::uint64_t> history(unsigned threads, std::uint64_t seed, int ticks) {
    Battle battle(lively::make_setup(60, seed), lively::make_parts(), lively::make_catalog(), with_threads(threads));
    std::vector<std::uint64_t> result;
    for (int i = 0; i < ticks; ++i) {
        battle.step();
        result.push_back(battle.digest());
    }
    return result;
}

FighterSpec at(float x, float y) {
    FighterSpec fighter;
    fighter.pose.position = {x, y, 0};
    return fighter;
}

// Решение, которое только считает вызовы.
struct CountingDecision final : DecisionPart {
    std::vector<Tick>* calls;
    explicit CountingDecision(std::vector<Tick>& c) : calls(&c) {}
    Decision decide(const DecisionInput& in) const override {
        calls->push_back(in.clock.tick);
        return {};
    }
};

struct EndlessActions final : Actions {
    ActionResult advance(const ActionInput& in) const override {
        return {in.self.pose, in.self.loadout, in.progress, {}, {}};
    }
};

// Превращает каждый выстрел в пролёт рядом с бойцом 0.
struct AlwaysNearMiss final : Ballistics {
    BallisticsResult advance(const BallisticsInput& in) const override {
        BallisticsResult result;
        for (const Launch& launch : in.launches) result.events.push_back({launch.shooter, NearMiss{{0}, {}, {}, {}, 1.0f}});
        return result;
    }
};

struct Silent final : Ballistics {
    BallisticsResult advance(const BallisticsInput& in) const override { return {in.previous, {}}; }
};

}  // namespace

TEST_CASE("насыщенный бой совпадает на каждом шаге при любом числе потоков") {
    const auto expected = history(1, 11, 400);
    CHECK(history(1, 11, 400) == expected);
    for (const unsigned threads : {2u, 3u, 4u, 8u}) {
        CAPTURE(threads);
        CHECK(history(threads, 11, 400) == expected);
    }
}

TEST_CASE("другое зерно даёт другой бой") { CHECK(history(1, 11, 20).back() != history(1, 12, 20).back()); }

TEST_CASE("насыщенный бой и правда насыщенный") {
    std::set<std::size_t> kinds;
    bool shells = false;
    Parts parts = lively::make_parts();
    auto journal = std::make_unique<lively::Journal>();
    journal->on_frame = [&](const Frame& frame) {
        for (const Event& event : frame.events) kinds.insert(event.body.index());
        shells = shells || !frame.projectiles.empty();
    };
    parts.journal = std::move(journal);
    Battle battle(lively::make_setup(60, 11), std::move(parts), lively::make_catalog(), with_threads(1));
    battle.run_seconds(20.0);
    CHECK(kinds.count(EventBody(ShotFired{}).index()) == 1);
    CHECK(kinds.count(EventBody(NearMiss{}).index()) == 1);
    CHECK(kinds.count(EventBody(Hit{}).index()) == 1);
    CHECK(kinds.count(EventBody(Sound{}).index()) == 1);
    CHECK(shells);
    CHECK(battle.stats().sharp_reactions > 0);
    int down = 0;
    for (const Body& body : battle.bodies()) down += body.condition != Condition::Active;
    CHECK(down > 0);
    CHECK(down < 60);
}

TEST_CASE("частота решений: в тылу раз в секунду, после пули рядом сразу и чаще") {
    std::vector<Tick> calls;
    Parts parts = lively::make_parts();
    parts.decision = std::make_unique<CountingDecision>(calls);
    parts.actions = std::make_unique<EndlessActions>();
    parts.ballistics = std::make_unique<AlwaysNearMiss>();
    BattleSetup setup;
    setup.fighters = {at(0, 0)};
    setup.scripted_launches = {{50, {}}};
    LoopSettings settings;
    settings.under_fire_s = 1.0f;
    Battle battle(std::move(setup), std::move(parts), lively::make_catalog(), settings);
    battle.run_seconds(5.0);

    // Пуля прошла на шаге 50, боец узнал на 51. Под огнём до шага 71, затем снова раз в 20 шагов.
    CHECK(calls == std::vector<Tick>{1, 20, 40, 51, 52, 56, 60, 64, 68, 72, 80, 100});
    CHECK(battle.stats().sharp_reactions == 1);
}

TEST_CASE("спокойные бойцы думают вразнобой, а не все в один шаг") {
    Parts parts = lively::make_parts();
    parts.actions = std::make_unique<EndlessActions>();
    parts.ballistics = std::make_unique<Silent>();
    std::size_t most = 0;
    auto journal = std::make_unique<lively::Journal>();
    journal->on_frame = [&](const Frame& frame) {
        if (frame.clock.tick > 20) most = std::max(most, frame.decisions.size());
    };
    parts.journal = std::move(journal);
    BattleSetup setup;
    for (int i = 0; i < 200; ++i) setup.fighters.push_back(at(static_cast<float>(i), 0));
    Battle battle(std::move(setup), std::move(parts), lively::make_catalog(), {});
    battle.run_seconds(5.0);
    CHECK(most == 10);  // 200 бойцов на 20 шагов
}

TEST_CASE("изменения применяются по порядку номеров") {
    Parts parts = lively::make_parts();
    auto journal = std::make_unique<lively::Journal>();
    bool ordered = true;
    journal->on_frame = [&](const Frame& frame) {
        for (std::size_t i = 1; i < frame.decisions.size(); ++i) {
            ordered = ordered && frame.decisions[i - 1].fighter < frame.decisions[i].fighter;
        }
    };
    parts.journal = std::move(journal);
    Battle battle(lively::make_setup(60, 3), std::move(parts), lively::make_catalog(), with_threads(4));
    battle.run_seconds(5.0);
    CHECK(ordered);
}

TEST_CASE("звук доходит только до тех, кто рядом") {
    struct Ears final : Perception {
        std::vector<std::atomic<int>>* heard;
        std::vector<Percept> observe(const PerceptionInput& in) const override {
            (*heard)[in.self.id.value] += static_cast<int>(in.sounds.size());
            return {};
        }
    };
    struct Bang final : Ballistics {
        BallisticsResult advance(const BallisticsInput& in) const override {
            BallisticsResult result;
            for (const Launch& launch : in.launches) {
                result.events.push_back({launch.shooter, Sound{SoundKind::Explosion, launch.muzzle, 50.0f}});
            }
            return result;
        }
    };
    std::vector<std::atomic<int>> heard(3);
    Parts parts = lively::make_parts();
    auto ears = std::make_unique<Ears>();
    ears->heard = &heard;
    parts.perception = std::move(ears);
    parts.actions = std::make_unique<EndlessActions>();
    parts.ballistics = std::make_unique<Bang>();
    BattleSetup setup;
    setup.fighters = {at(0, 0), at(49, 0), at(51, 0)};
    setup.scripted_launches = {{2, {}}};
    Battle battle(std::move(setup), std::move(parts), lively::make_catalog(), {});
    battle.run_seconds(1.0);
    CHECK(heard[0] == 1);
    CHECK(heard[1] == 1);
    CHECK(heard[2] == 0);
}

TEST_CASE("погибший не думает и не действует, начатое дело прервано") {
    std::vector<Tick> calls;
    Parts parts = lively::make_parts();
    parts.decision = std::make_unique<CountingDecision>(calls);
    BattleSetup setup;
    setup.fighters = {at(0, 0)};
    setup.fighters[0].state.condition = Condition::Dead;
    Battle battle(std::move(setup), std::move(parts), lively::make_catalog(), {});
    battle.run_seconds(3.0);
    CHECK(calls.empty());
    CHECK(battle.bodies()[0].pose.position == Vec3{});
}

TEST_CASE("ошибка в части выходит наружу из любого потока") {
    struct Broken final : Perception {
        std::vector<Percept> observe(const PerceptionInput& in) const override {
            if (in.self.id.value == 37) throw std::runtime_error("сломалось");
            return {};
        }
    };
    for (const unsigned threads : {1u, 4u}) {
        Parts parts = lively::make_parts();
        parts.perception = std::make_unique<Broken>();
        Battle battle(lively::make_setup(60, 1), std::move(parts), lively::make_catalog(), with_threads(threads));
        CHECK_THROWS_WITH_AS(battle.step(), "сломалось", std::runtime_error);
    }
}

TEST_CASE("плохие настройки и неполный набор частей отвергаются") {
    LoopSettings bad;
    bad.think_quiet_ticks = 0;
    CHECK_THROWS_AS(Battle({}, lively::make_parts(), lively::make_catalog(), bad), std::invalid_argument);
    Parts parts = lively::make_parts();
    parts.state.reset();
    CHECK_THROWS_AS(Battle({}, std::move(parts), lively::make_catalog(), {}), std::invalid_argument);
    BattleSetup setup;
    setup.fighters = {at(std::numeric_limits<float>::quiet_NaN(), 0)};
    CHECK_THROWS_AS(Battle(std::move(setup), lively::make_parts(), lively::make_catalog(), {}), std::logic_error);
}

TEST_CASE("каталог без размеров тела отвергается до боя") {
    CHECK_THROWS_AS(Battle({}, lively::make_parts(), {}, {}), std::invalid_argument);
    Catalog partial;
    partial.body.set(Stance::Standing, false, {1.5f, 1.25f, 1.75f, 0.25f, 0.25f});
    CHECK_THROWS_AS(Battle({}, lively::make_parts(), partial, {}), std::invalid_argument);
}

TEST_CASE("журнал закрывается один раз, дальше шагать нельзя") {
    int finished = 0;
    Parts parts = lively::make_parts();
    auto journal = std::make_unique<lively::Journal>();
    journal->finished = &finished;
    parts.journal = std::move(journal);
    Battle battle({}, std::move(parts), lively::make_catalog(), {});
    battle.run_seconds(1.0);
    battle.finish();
    battle.finish();
    CHECK(finished == 1);
    CHECK_THROWS_AS(battle.step(), std::logic_error);
}

namespace {

// Что решению выпало из постоянной последовательности: номер бойца, шаг, число.
struct SteadyDecision final : DecisionPart {
    std::vector<std::array<std::uint64_t, 3>>* seen;
    std::mutex* lock;
    SteadyDecision(std::vector<std::array<std::uint64_t, 3>>& s, std::mutex& m) : seen(&s), lock(&m) {}
    Decision decide(const DecisionInput& in) const override {
        Random steady = in.steady;
        const std::lock_guard guard(*lock);
        seen->push_back({in.self.id.value, static_cast<std::uint64_t>(in.clock.tick), steady.next()});
        return {};
    }
};

std::vector<std::array<std::uint64_t, 3>> steady_draws(unsigned threads, std::uint64_t seed) {
    std::vector<std::array<std::uint64_t, 3>> seen;
    std::mutex lock;
    Parts parts = lively::make_parts();
    parts.decision = std::make_unique<SteadyDecision>(seen, lock);
    Battle battle(lively::make_setup(60, seed), std::move(parts), lively::make_catalog(), with_threads(threads));
    for (int i = 0; i < 100; ++i) battle.step();
    std::sort(seen.begin(), seen.end());
    return seen;
}

}  // namespace

TEST_CASE("постоянная случайность решения: своя у каждого бойца и одна на весь бой") {
    const auto draws = steady_draws(1, 11);
    std::map<std::uint64_t, std::uint64_t> by_fighter;
    std::set<std::uint64_t> different;
    for (const auto& [fighter, tick, number] : draws) {
        CHECK(by_fighter.try_emplace(fighter, number).first->second == number);
        different.insert(number);
    }
    CHECK(by_fighter.size() == 60);
    CHECK(draws.size() > 120);  // каждый решал не один раз
    CHECK(different.size() > 55);
    CHECK(steady_draws(4, 11) == draws);
    CHECK(steady_draws(1, 12) != draws);
}

namespace {

struct ShotLog {
    std::map<std::uint32_t, Tick> last_shot;  // по номеру бойца
    int checked = 0, silent = 0;
};

// То стреляет, то выглядывает, и сверяет, что ему сказали о его последней пуле.
struct ShotDecision final : DecisionPart {
    ShotLog* log;
    explicit ShotDecision(ShotLog& l) : log(&l) {}
    Decision decide(const DecisionInput& in) const override {
        const auto shot = log->last_shot.find(in.self.id.value);
        if (shot == log->last_shot.end()) {
            CHECK_FALSE(in.since_shot_s.has_value());
            ++log->silent;
        } else {
            REQUIRE(in.since_shot_s.has_value());
            CHECK(*in.since_shot_s == doctest::Approx(static_cast<float>(in.clock.tick - shot->second) * in.clock.dt()));
            ++log->checked;
        }
        Decision decision;
        // Каждый третий боец не стреляет вовсе.
        const bool shoots = in.self.id.value % 3 != 0 && in.activity.action.kind != ActionKind::Shoot;
        decision.action = {shoots ? ActionKind::Shoot : ActionKind::Peek, {50.0f, 50.0f, 0.0f}, Stance::Crouching};
        return decision;
    }
};

struct ShotRecorder final : Ballistics {
    ShotLog* log;
    explicit ShotRecorder(ShotLog& l) : log(&l) {}
    BallisticsResult advance(const BallisticsInput& in) const override {
        for (const Launch& launch : in.launches) {
            if (launch.shooter) log->last_shot[launch.shooter->value] = in.clock.tick;
        }
        return {};
    }
};

}  // namespace

TEST_CASE("решение знает, давно ли боец стрелял сам, и что не стрелял вовсе") {
    ShotLog log;
    Parts parts = lively::make_parts();
    parts.decision = std::make_unique<ShotDecision>(log);
    parts.ballistics = std::make_unique<ShotRecorder>(log);
    Battle battle(lively::make_setup(12, 5), std::move(parts), lively::make_catalog(), with_threads(1));
    for (int i = 0; i < 400; ++i) battle.step();
    CHECK(log.checked > 20);
    CHECK(log.silent > 20);
}

namespace {

// Целится, потом делает шаг. Запоминает, что ему говорили о заслонённых выстрелах.
struct BlockedDecision final : DecisionPart {
    std::vector<std::vector<Vec3>>* told;
    explicit BlockedDecision(std::vector<std::vector<Vec3>>& t) : told(&t) {}
    Decision decide(const DecisionInput& in) const override {
        if (in.self.id.value != 0) return {};
        told->emplace_back(in.blocked_shots.begin(), in.blocked_shots.end());
        const auto turn = static_cast<float>(told->size());
        Decision decision;
        decision.action = {told->size() == 3 ? ActionKind::MoveTo : ActionKind::Shoot, {50.0f, 10.0f * turn, 0.0f}, Stance::Standing};
        return decision;
    }
};

struct AlwaysBlocked final : callsign::Actions {
    ActionResult advance(const ActionInput& in) const override {
        ActionResult result{in.self.pose, in.self.loadout, in.progress, {}, {}};
        const bool moves = in.progress.action.kind == ActionKind::MoveTo;
        if (moves) result.pose.position.x += 1.0f;
        result.progress.phase = moves ? ActionPhase::Done : ActionPhase::Failed;
        return result;
    }
};

}  // namespace

TEST_CASE("куда пулю заслонило, боец помнит, пока не сменил место") {
    std::vector<std::vector<Vec3>> told;
    Parts parts = lively::make_parts();
    parts.decision = std::make_unique<BlockedDecision>(told);
    parts.actions = std::make_unique<AlwaysBlocked>();
    Battle battle(lively::make_setup(2, 5), std::move(parts), lively::make_catalog(), with_threads(1));
    while (told.size() < 5) battle.step();
    CHECK(told[0].empty());
    CHECK(told[1] == std::vector{Vec3{50.0f, 10.0f, 0.0f}});
    CHECK(told[2] == std::vector{Vec3{50.0f, 10.0f, 0.0f}, Vec3{50.0f, 20.0f, 0.0f}});
    CHECK(told[3].empty());
    CHECK(told[4] == std::vector{Vec3{50.0f, 40.0f, 0.0f}});
}

TEST_CASE("залп слышен каждому своими звуками и в порядке событий при любом числе потоков") {
    constexpr int kFighters = 30, kSounds = 200;
    const auto origin = [](int n) { return Vec3{static_cast<float>(n * 37 % 300), 0, 0}; };
    const auto radius = [](int n) { return n % 7 == 0 ? -1.0f : static_cast<float>(10 + n % 50); };
    struct Ears final : Perception {
        std::vector<std::vector<float>>* heard;  // у каждого бойца свой список, потоки не мешают друг другу
        std::vector<Percept> observe(const PerceptionInput& in) const override {
            for (const Sound& sound : in.sounds) (*heard)[in.self.id.value].push_back(sound.origin.x);
            return {};
        }
    };
    struct Bangs final : Ballistics {
        BallisticsResult advance(const BallisticsInput& in) const override {
            BallisticsResult result;
            for (const Launch& launch : in.launches) {
                result.events.push_back({launch.shooter, Sound{SoundKind::Explosion, launch.muzzle, launch.aim_point.x}});
            }
            return result;
        }
    };
    std::vector<std::vector<float>> expected(kFighters);
    for (int i = 0; i < kFighters; ++i) {
        for (int n = 0; n < kSounds; ++n) {
            if (radius(n) >= 0.0f && std::abs(origin(n).x - static_cast<float>(i * 10)) <= radius(n)) {
                expected[static_cast<std::size_t>(i)].push_back(origin(n).x);
            }
        }
    }
    for (const unsigned threads : {1u, 4u, 15u}) {
        CAPTURE(threads);
        std::vector<std::vector<float>> heard(kFighters);
        Parts parts = lively::make_parts();
        auto ears = std::make_unique<Ears>();
        ears->heard = &heard;
        parts.perception = std::move(ears);
        parts.actions = std::make_unique<EndlessActions>();
        parts.ballistics = std::make_unique<Bangs>();
        BattleSetup setup;
        for (int i = 0; i < kFighters; ++i) setup.fighters.push_back(at(static_cast<float>(i * 10), 0));
        for (int n = 0; n < kSounds; ++n) setup.scripted_launches.push_back({2, {std::nullopt, {}, origin(n), {radius(n), 0, 0}}});
        Battle battle(std::move(setup), std::move(parts), lively::make_catalog(), with_threads(threads));
        battle.run_seconds(1.0);
        CHECK(heard == expected);
    }
}
