#include "yard.hpp"

// Каждая величина состояния и характера проверяется отдельно: остальные в это время средние.
using namespace yard;

namespace {

using Change = std::function<void(Yard&)>;

constexpr Action kFire{ActionKind::Shoot, {50, 60, 0}, {}};
constexpr Action kThrow{ActionKind::ThrowGrenade, {50, 40, 0}, {}};

float error_of(const Action& action, const Change& change) {
    Yard y;
    change(y);
    y.run(action);
    REQUIRE_FALSE(y.launches.empty());
    return y.launches[0].second.aim_error_rad;
}
float aim_error(const Change& change) { return error_of(kFire, change); }
float throw_error(const Change& change) { return error_of(kThrow, change); }

float reload_time(const Change& change) {
    Yard y;
    y.body.loadout.rounds_loaded = 0;
    change(y);
    return y.run({ActionKind::Reload, {}, {}});
}

float mean_burst(const Change& change) {
    Yard y;
    change(y);
    const int spare = y.body.loadout.rounds_spare;
    constexpr int bursts = 600;
    for (int i = 0; i < bursts; ++i) {
        y.body.loadout.rounds_loaded = 30;
        y.body.loadout.rounds_spare = spare;
        y.run(kFire);
    }
    return static_cast<float>(y.launches.size()) / bursts;
}

const Change calm = [](Yard&) {};
const Change suppressed = [](Yard& y) { y.state.suppression = 1; };
const Change afraid = [](Yard& y) { y.state.fear = 1; };
const Change novice = [](Yard& y) { y.state.experience = 0; };
const Change veteran = [](Yard& y) { y.state.experience = 1; };
const Change tired = [](Yard& y) { y.state.fatigue = 1; };
Change wounded(BodyRegion region, float bleeding = 0.5f) {
    return [=](Yard& y) { y.state.wounds = {{region, 0.5f, bleeding}}; };
}

}  // namespace

TEST_CASE("ошибка прицела: каждая причина сама по себе") {
    const float base = aim_error(calm);
    CHECK(base == doctest::Approx(0.0066f));
    CHECK(aim_error(suppressed) == doctest::Approx(base * number("under_fire_error")));
    CHECK(aim_error(afraid) == doctest::Approx(base * number("fear_error")));
    CHECK(aim_error(tired) == doctest::Approx(base * number("fatigue_error")));
    CHECK(aim_error(novice) == doctest::Approx(base * number("novice_error")));
    CHECK(aim_error(veteran) == doctest::Approx(base / number("novice_error")));
    const float arm = number("arm_wound_error") * 0.5f;
    CHECK(aim_error(wounded(BodyRegion::Arm)) == doctest::Approx(base * (1 + arm)));
    CHECK(aim_error(wounded(BodyRegion::Arm, 0)) == doctest::Approx(base * (1 + arm * number("treated_wound_share"))));
    CHECK(aim_error(wounded(BodyRegion::Leg)) == doctest::Approx(base * (1 + arm * number("other_wound_share"))));
}

TEST_CASE("ошибка броска: подавление, страх, рана руки и опыт") {
    const float base = throw_error(calm);
    CHECK(base == doctest::Approx(0.05f));
    CHECK(throw_error(suppressed) == doctest::Approx(base * (1 + number("throw_stress_error"))));
    CHECK(throw_error(afraid) == doctest::Approx(base * (1 + number("throw_stress_error"))));
    CHECK(throw_error(wounded(BodyRegion::Arm)) == doctest::Approx(base * (1 + 0.5f * number("arm_wound_error"))));
    CHECK(throw_error(novice) == doctest::Approx(base * number("novice_error")));
    CHECK(throw_error(veteran) == doctest::Approx(base / number("novice_error")));
}

TEST_CASE("время работы руками: подавление, страх, рана руки и опыт") {
    const float base = reload_time(calm);
    const float reload = 5.0f, tick = 0.051f;
    CHECK(std::abs(reload_time(suppressed) - base - reload * number("stress_slowdown")) < tick);
    CHECK(std::abs(reload_time(afraid) - base - reload * number("stress_slowdown")) < tick);
    CHECK(std::abs(reload_time(wounded(BodyRegion::Arm)) - base - reload * 0.5f * number("arm_wound_slowdown")) < tick);
    CHECK(std::abs(reload_time(novice) - base - reload * (number("novice_slowdown") - 1)) < tick);
    CHECK(reload_time(veteran) < base - 0.5f);
}

TEST_CASE("длина очереди: страх удлиняет, последние магазины укорачивают, сорвавшийся не бережёт") {
    const float base = mean_burst(calm);
    CHECK(mean_burst(afraid) > 1.2f * base);
    const Change last = [](Yard& y) { y.body.loadout.rounds_spare = 0; };
    const Change last_apathetic = [](Yard& y) {
        y.body.loadout.rounds_spare = 0;
        y.state.fear_stage = FearStage::Apathetic;
    };
    CHECK(mean_burst(last) < 0.7f * base);
    CHECK(mean_burst(last_apathetic) > 0.85f * base);
}

TEST_CASE("дисциплинированный начинает беречь патроны раньше") {
    // 30 в магазине и 40 в запасе: дисциплинированному это уже мало (порог 90), недисциплинированному ещё нет (порог 30).
    const auto shrink = [](float discipline) {
        const auto burst = [&](int spare) {
            return mean_burst([&](Yard& y) { y.character.discipline = discipline; y.body.loadout.rounds_spare = spare; });
        };
        return burst(40) / burst(300);
    };
    CHECK(shrink(1.0f) < 0.8f);
    CHECK(shrink(0.0f) > 0.9f);
}

TEST_CASE("перевязка под огнём или в страхе иногда не выходит, бинт потрачен, в тишине выходит всегда") {
    const auto failures = [](const Change& change) {
        int failed = 0;
        for (std::uint64_t seed = 1; seed <= 200; ++seed) {
            Yard y(make_flat_map(25, 25), seed);
            y.body.pose.position = {10, 10, 0};
            y.state.wounds = {{BodyRegion::Leg, 0.3f, 0.3f}};
            change(y);
            y.run({ActionKind::BandageSelf, {}, {}});
            CHECK(y.body.loadout.bandages == 1);
            const bool done = y.progress.phase == ActionPhase::Done;
            CHECK(y.events.size() == (done ? 1 : 0));
            failed += done ? 0 : 1;
        }
        return failed;
    };
    CHECK(failures(calm) == 0);
    for (const Change& change : {suppressed, afraid}) {
        const int failed = failures(change);
        CHECK(failed > 40);
        CHECK(failed < 80);
    }
}
