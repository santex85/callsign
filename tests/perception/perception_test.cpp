// Настоящие зрение и слух. Вероятности проверяются частотами на многих зёрнах, границы на каждом ответе.

#include "callsign/perception/perception.hpp"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <filesystem>
#include <functional>
#include <memory>
#include <numbers>
#include <stdexcept>
#include <variant>
#include <vector>

#include "../support/catalog.hpp"
#include "callsign/data/loader.hpp"
#include "callsign/terrain/terrain.hpp"
#include "doctest/doctest.h"

using namespace callsign;

namespace {

constexpr float pi = std::numbers::pi_v<float>;
constexpr float north = pi / 2;
constexpr float night = 0.05f;
constexpr float worst = 2.5f;  // ошибка не больше обычной, умноженной на это

using support::catalog;
const ParameterTable& numbers() {
    static const ParameterTable table =
        make_data()->load_parameters(std::filesystem::path(CALLSIGN_DATA_DIR) / "perception/numbers.toml");
    return table;
}
float number(const char* name) { return static_cast<float>(numbers().at(name).value); }

// Земля, которая считает лучи.
struct CountingTerrain final : Terrain {
    std::unique_ptr<Terrain> real;
    mutable std::atomic<long> rays = 0;
    explicit CountingTerrain(const MapDesc& map) : real(make_terrain(map)) {}
    bool contains(Vec2 p) const override { return real->contains(p); }
    float height_at(Vec2 p) const override { return real->height_at(p); }
    bool has_overhead_cover(Vec3 p) const override { return real->has_overhead_cover(p); }
    VisibilityAnswer visibility(const VisibilityQuery& q) const override {
        ++rays;
        return real->visibility(q);
    }
};

// Боец 0 стоит в (50, 10) и смотрит на север.
struct Stage {
    MapDesc map = make_flat_map(100.0f, 100.0f);
    std::vector<Body> bodies;
    std::vector<Flare> flares;
    Environment environment;
    Character character;
    FighterState state;
    Knowledge known;
    std::vector<Sound> sounds;
    std::vector<EventBody> own_events;
    std::uint64_t seed = 1;

    Stage() { add({50, 10, 0}, Side::Ours).pose.facing_rad = north; }

    Body& add(Vec3 place, Side side = Side::Theirs, Stance stance = Stance::Standing) {
        Body body;
        body.id = {static_cast<std::uint32_t>(bodies.size())};
        body.side = side;
        body.pose.position = place;
        body.pose.facing_rad = -north;
        body.pose.stance = stance;
        bodies.push_back(body);
        return bodies.back();
    }
    void wall(float y, Material material, float height = 3.0f) {
        map.obstacles.push_back({{0, y, 0}, {100, y + 1, height}, material});
    }
    void remembers(FighterId who, Vec3 where, Tick when = 0) {
        Contact contact;
        contact.subject = who;
        contact.last_position = where;
        contact.confidence = 1.0f;
        contact.last_noticed = when;
        known.contacts.push_back(contact);
    }

    using Visit = std::function<void(Tick, const std::vector<Percept>&)>;
    void play(int ticks, const Visit& visit) const {
        const auto land = make_terrain(map);
        const auto senses = make_perception(*land, catalog().body, numbers());
        SpatialIndex nearby;
        nearby.rebuild(bodies, 10.0f);
        std::vector<FighterId> shooters;
        for (const Body& body : bodies) {
            if (body.fired) shooters.push_back(body.id);
        }
        for (Tick tick = 1; tick <= ticks; ++tick) {
            visit(tick, senses->observe({{tick, 20}, RandomSource(seed, tick).stream(RandomUse::Perception, FighterId{0}),
                                         {bodies, nearby, environment, flares, shooters}, bodies[0], character, state, own_events, sounds, &known}));
        }
    }
    template <class Kind>
    std::vector<Kind> all(int ticks) const {
        std::vector<Kind> result;
        play(ticks, [&](Tick, const std::vector<Percept>& percepts) {
            for (const Percept& p : percepts) {
                if (const auto* found = std::get_if<Kind>(&p)) result.push_back(*found);
            }
        });
        return result;
    }
    // Сколько раз за шаг в среднем замечен хоть кто-то.
    double rate(int ticks = 20000) const { return static_cast<double>(all<SeenFighter>(ticks).size()) / ticks; }
    double mean_notice_s() const { return -0.05 / std::log1p(-rate()); }
};

double mean_notice_at(float distance, const std::function<void(Stage&)>& change = [](Stage&) {}) {
    Stage stage;
    stage.map = make_flat_map(100.0f, 400.0f);
    stage.add({50, 10 + distance, 0}).velocity = {0, -2, 0};
    change(stage);
    return stage.mean_notice_s();
}

float angle(Vec3 a, Vec3 b) { return std::acos(std::clamp(dot(a, b) / (length(a) * length(b)), -1.0f, 1.0f)); }

}  // namespace

// --- Чего боец не должен знать ---

TEST_CASE("за стеной, за холмом и в окопе никого не видно, даже того, за кем следил") {
    const auto hidden = [](const char* name, const std::function<void(Stage&)>& hide, Stance stance) {
        Stage stage;
        Body& enemy = stage.add({50, 40, 0}, Side::Theirs, stance);
        hide(stage);
        enemy.pose.position.z = make_terrain(stage.map)->height_at({50, 40});
        enemy.fired = true;
        stage.remembers({1}, {50, 40, 0});
        for (const float light : {1.0f, night}) {
            stage.environment.light = light;
            stage.flares = {{{0}, {50, 60, 200}, 300000.0f, 0.0f}};
            INFO(name, " ", light);
            CHECK(stage.all<SeenFighter>(4000).empty());
        }
    };
    const auto strip = [](Stage& stage, float from, float to, float height) {
        for (MapTile& tile : stage.map.tiles) {
            for (std::size_t i = 0; i < tile.heights.size(); ++i) {
                const float y = static_cast<float>(tile.y) * 25.0f + (static_cast<float>(i / 100) + 0.5f) * 0.25f;
                if (y >= from && y < to) tile.heights[i] = height;
            }
        }
    };
    hidden("стена", [](Stage& s) { s.wall(30, Material::Brick); }, Stance::Standing);
    hidden("холм", [&](Stage& s) { strip(s, 20, 30, 3.0f); }, Stance::Standing);
    hidden("окоп", [&](Stage& s) { strip(s, 39, 41, -1.1f); strip(s, 38, 39, 0.55f); }, Stance::Crouching);
}

TEST_CASE("за спиной не видно") {
    Stage stage;
    stage.add({50, 2, 0}).fired = true;
    stage.remembers({1}, {50, 2, 0});
    CHECK(stage.all<SeenFighter>(4000).empty());
    stage.bodies[0].pose.facing_rad = -north;
    CHECK_FALSE(stage.all<SeenFighter>(4000).empty());
}

TEST_CASE("соседа вплотную знает, даже лёжа к нему спиной; через стену и в двух шагах уже нет") {
    const auto behind = [](float metres, bool wall) {
        Stage stage;
        stage.bodies[0].pose.stance = Stance::Prone;
        stage.add({50, 10 - metres, 0}, Side::Ours, Stance::Prone);
        if (wall) stage.wall(8.7f, Material::Brick);
        return stage.all<SeenFighter>(20);
    };
    const auto close = behind(1.0f, false);
    REQUIRE(close.size() == 20);  // на каждом шаге
    CHECK(close[0].subject == FighterId{1});
    CHECK(close[0].side == Side::Ours);
    CHECK(close[0].position_error_m < 0.2f);
    CHECK(close[0].condition == Condition::Active);
    CHECK_FALSE(behind(1.4f, false).empty());
    CHECK(behind(3.0f, false).empty());
    CHECK(behind(1.4f, true).empty());
}

TEST_CASE("догадка не становится увиденным") {
    // Помнит врага там, где его нет, а настоящий стоит в стороне за стеной.
    Stage stage;
    stage.wall(60, Material::Brick);
    stage.add({80, 70, 0});
    stage.remembers({1}, {50, 30, 0});
    stage.known.contacts.push_back({7, std::nullopt, Side::Theirs, {45, 30, 0}, 1.0f, 1.0f, 0});
    CHECK(stage.all<SeenFighter>(4000).empty());
}

TEST_CASE("память о враге в другом месте не помогает найти его настоящего") {
    const auto sightings = [](Vec3 remembered) {
        Stage stage;
        stage.add({70, 50, 0});
        stage.remembers({1}, remembered);
        // Зёрна, а не шаги: память держится только две секунды.
        int count = 0;
        for (std::uint64_t seed = 1; seed <= 500; ++seed) {
            stage.seed = seed;
            count += static_cast<int>(stage.all<SeenFighter>(20).size());
        }
        return count;
    };
    const int wrong = sightings({30, 50, 0}), right = sightings({70, 50, 0}), none = sightings({50, 5, 0});
    CHECK(wrong == none);
    CHECK(right > 4 * wrong);
}

TEST_CASE("чужая рассказанная правда: зрение не зависит от уверенности и стороны в памяти") {
    Stage stage;
    stage.add({50, 50, 0}, Side::Theirs);
    stage.remembers({1}, {50, 50, 0});
    stage.known.contacts[0].side = Side::Ours;  // ошибся
    bool seen = false;
    for (const SeenFighter& each : stage.all<SeenFighter>(40)) {
        seen = true;
        CHECK(each.side == Side::Theirs);
    }
    CHECK(seen);
}

// --- Зрение ---

TEST_CASE("идущего днём находят за время из источника") {
    CHECK(mean_notice_at(100) == doctest::Approx(2.6).epsilon(0.15));
    CHECK(mean_notice_at(200) == doctest::Approx(3.9).epsilon(0.15));
    CHECK(mean_notice_at(300) == doctest::Approx(17.6).epsilon(0.25));
}

TEST_CASE("замечают тем хуже, чем дальше, темнее, мельче и неподвижнее цель") {
    const double base = mean_notice_at(80);
    CHECK(mean_notice_at(30) < base);
    CHECK(mean_notice_at(150) > base);
    CHECK(mean_notice_at(80, [](Stage& s) { s.environment.light = 0.3f; }) > 1.2 * base);
    CHECK(mean_notice_at(80, [](Stage& s) { s.bodies[1].velocity = {}; }) > 1.5 * base);
    CHECK(mean_notice_at(80, [](Stage& s) { s.bodies[1].pose.stance = Stance::Prone; }) > 1.2 * base);
}

TEST_CASE("без сна, уставший и рассеянный замечает хуже") {
    const double base = mean_notice_at(80);
    CHECK(mean_notice_at(80, [](Stage& s) { s.state.hours_awake = 48; }) == doctest::Approx(base / 0.5625).epsilon(0.15));
    CHECK(mean_notice_at(80, [](Stage& s) { s.state.fatigue = 1; }) > 1.2 * base);
    CHECK(mean_notice_at(80, [](Stage& s) { s.character.observation = 0; }) > 1.5 * base);
    CHECK(mean_notice_at(80, [](Stage& s) { s.character.observation = 1; }) < 0.7 * base);
}

TEST_CASE("ночью без луны человека видно только вблизи, в полной темноте совсем нет") {
    const auto seen_at = [](float distance, float light) {
        Stage stage;
        stage.environment.light = light;
        stage.add({50, 10 + distance, 0});
        return !stage.all<SeenFighter>(20000).empty();
    };
    CHECK(seen_at(20, night));
    CHECK_FALSE(seen_at(50, night));
    CHECK(seen_at(50, 1.0f));
    CHECK_FALSE(seen_at(2, 0.0f));
}

TEST_CASE("осветительная мина показывает людей в поле, но не в тени от неё") {
    Stage stage;
    stage.environment.light = night;
    stage.add({50, 70, 0});
    CHECK(stage.all<SeenFighter>(4000).empty());
    stage.flares = {{{0}, {50, 90, 300}, 300000.0f, 5.0f}};
    CHECK_FALSE(stage.all<SeenFighter>(4000).empty());
    // Навес над врагом: сам он виден сбоку, но свет сверху до него не доходит.
    stage.map.obstacles.push_back({{40, 60, 2.5f}, {60, 80, 2.7f}, Material::Wood});
    CHECK(stage.all<SeenFighter>(4000).empty());
}

TEST_CASE("саму мину видно с любой стороны, но не из-под крыши") {
    Stage stage;
    stage.environment.light = night;
    stage.flares = {{{0}, {50, 0, 300}, 300000.0f, 1.5f}};
    const auto seen = stage.all<SeenFlare>(3);
    REQUIRE(seen.size() == 3);
    CHECK(seen[0].age_s == 1.5f);
    CHECK(length(seen[0].direction) == doctest::Approx(1.0f));
    CHECK(seen[0].direction.z > 0.99f);
    stage.map.obstacles.push_back({{45, 5, 2.5f}, {55, 15, 2.7f}, Material::Wood});
    CHECK(stage.all<SeenFlare>(3).empty());
}

TEST_CASE("дымка: дальше предела людей не видно, ближе видно хуже") {
    const auto haze = [](Stage& s) { s.environment.haze_visibility_m = 80.0f; };
    CHECK(mean_notice_at(50, haze) > 1.2 * mean_notice_at(50));
    Stage stage;
    haze(stage);
    stage.add({50, 91, 0});
    CHECK(stage.all<SeenFighter>(20000).empty());
}

TEST_CASE("вспышка: ночью сквозь листву видно отсвет, днём нет, сквозь стену никогда") {
    const auto flashes = [](Material material, float light) {
        Stage stage;
        stage.environment.light = light;
        stage.wall(50, material);
        stage.add({50, 70, 0}).fired = true;
        return stage.all<SeenFighter>(2000);
    };
    const auto glow = flashes(Material::Foliage, night);
    CHECK(glow.size() > 400);
    for (const SeenFighter& each : glow) {
        CHECK(each.firing);
        CHECK_FALSE(each.subject.has_value());
        CHECK_FALSE(each.side.has_value());
        CHECK_FALSE(each.stance.has_value());
        CHECK(each.position_error_m > 9.0f);  // до стрелка 60 м
    }
    CHECK(flashes(Material::Foliage, 1.0f).empty());
    CHECK(flashes(Material::Wood, night).empty());
}

TEST_CASE("по одной вспышке не узнать даже того, кого боец помнит") {
    Stage stage;
    stage.environment.light = night;
    stage.add({50, 80, 0}, Side::Theirs, Stance::Prone).fired = true;
    stage.remembers({1}, {50, 80, 0});
    stage.known.contacts[0].side = Side::Theirs;
    const auto seen = stage.all<SeenFighter>(200);
    REQUIRE_FALSE(seen.empty());
    for (const SeenFighter& each : seen) {
        CHECK_FALSE(each.subject.has_value());
        CHECK_FALSE(each.side.has_value());
        CHECK_FALSE(each.stance.has_value());
    }
}

TEST_CASE("вспышку видно и далеко за тем местом, где виден человек") {
    Stage stage;
    stage.map = make_flat_map(100.0f, 1200.0f);
    stage.environment.light = night;
    stage.add({50, 700, 0}).fired = true;
    CHECK_FALSE(stage.all<SeenFighter>(200).empty());
    stage.bodies[1].fired = false;
    CHECK(stage.all<SeenFighter>(200).empty());
    stage.bodies[1].fired = true;
    stage.bodies[1].pose.position.y = 1100;  // дальше flash_sight_m
    CHECK(stage.all<SeenFighter>(200).empty());
}

TEST_CASE("дальних вспышек за шаг замечают немного, и шанс у всех одинаковый") {
    // Сначала длинный ряд тех, кто не подходит: одни рядом, другие дальше предела. Они не должны никого обделить.
    Stage stage;
    stage.map = make_flat_map(100.0f, 1200.0f);
    stage.environment.light = night;
    stage.wall(18, Material::Brick, 1.0f);
    for (int i = 0; i < 40; ++i) stage.add({30.0f + static_cast<float>(i), 20, 0}, Side::Theirs, Stance::Prone).fired = true;
    for (int i = 0; i < 40; ++i) stage.add({30.0f + static_cast<float>(i), 1100, 0}).fired = true;
    for (int i = 0; i < 16; ++i) stage.add({20.0f + 4.0f * static_cast<float>(i), 90, 0}).fired = true;
    constexpr int ticks = 2000;
    std::vector<int> by_place(4);
    stage.play(ticks, [&](Tick, const std::vector<Percept>& percepts) {
        CHECK(percepts.size() <= 8);
        for (const Percept& p : percepts) {
            // Вбок на глаз ошибаются мало, поэтому видно, из какой четверти вспышка.
            const auto* seen = std::get_if<SeenFighter>(&p);
            REQUIRE(seen);
            const Vec3 way = seen->position - stage.bodies[0].pose.position;
            const float x = 50.0f + way.x / way.y * 80.0f;
            ++by_place[static_cast<std::size_t>(std::clamp((x - 18.0f) / 16.0f, 0.0f, 3.0f))];
        }
    });
    // Из 16 смотрят на 8, замечают 95%: на четвёртку выходит 1,9 за шаг.
    for (const int count : by_place) CHECK(count / static_cast<double>(ticks) == doctest::Approx(1.9).epsilon(0.05));
}

TEST_CASE("вспышку ночью замечают чаще, чем днём") {
    const auto count = [](float light) {
        Stage stage;
        stage.environment.light = light;
        stage.add({50, 90, 0}).fired = true;
        int flashes = 0;
        for (const SeenFighter& each : stage.all<SeenFighter>(4000)) flashes += each.firing ? 1 : 0;
        return flashes;
    };
    CHECK(count(night) > 2 * count(1.0f));
}

TEST_CASE("издалека не понять, свой ли это") {
    Stage stage;
    stage.map = make_flat_map(100.0f, 400.0f);
    stage.add({50, 40, 0});
    stage.add({55, 290, 0});
    int near = 0, far = 0;
    for (const SeenFighter& each : stage.all<SeenFighter>(4000)) {
        (each.subject == FighterId{1} ? near : far)++;
        CHECK(each.side.has_value() == (each.subject == FighterId{1}));
    }
    CHECK(near > 0);
    CHECK(far > 0);
}

TEST_CASE("чем дальше, тем меньше уверен, свой ли это, и тем чаще ошибается") {
    Stage stage;
    stage.map = make_flat_map(100.0f, 400.0f);
    for (const Side side : {Side::Ours, Side::Theirs}) {
        for (int i = 0; i < 4; ++i) stage.add({20.0f + 15.0f * static_cast<float>(i), 130, 0}, side);  // видимое расстояние около 120 м
        for (int i = 0; i < 4; ++i) stage.add({20.0f + 15.0f * static_cast<float>(i), 190, 0}, side);  // около 180 м
    }
    struct Guess {
        int right = 0, all = 0;
        float sure = 0.0f;
    } near, far;
    for (const SeenFighter& each : stage.all<SeenFighter>(20000)) {
        const Body& body = stage.bodies[each.subject->value];
        CHECK_FALSE(each.side.has_value());
        REQUIRE(each.looks_own.has_value());
        Guess& guess = body.pose.position.y < 150.0f ? near : far;
        ++guess.all;
        guess.right += (*each.looks_own > 0.5f) == (body.side == Side::Ours) ? 1 : 0;
        guess.sure += std::max(*each.looks_own, 1.0f - *each.looks_own);
    }
    REQUIRE(near.all > 1000);
    REQUIRE(far.all > 1000);
    CHECK(near.sure / static_cast<float>(near.all) > far.sure / static_cast<float>(far.all) + 0.1f);
    for (const Guess& guess : {near, far}) {
        CHECK(guess.right < guess.all);
        CHECK(std::abs(static_cast<float>(guess.right) - guess.sure) / static_cast<float>(guess.all) < 0.04f);
    }
}

TEST_CASE("следит издалека: новое замечает не каждый взгляд, а раз в несколько секунд") {
    Stage stage;
    stage.map = make_flat_map(100.0f, 400.0f);
    stage.add({50, 150, 0});
    stage.remembers(FighterId{1}, {50, 150, 0});
    int looks = 0, signs = 0;
    for (std::uint64_t seed = 1; seed <= 1500; ++seed) {
        stage.seed = seed;
        for (const SeenFighter& each : stage.all<SeenFighter>(20)) {  // секунда: пока помнит, что следит
            ++looks;
            signs += each.looks_own ? 1 : 0;
        }
    }
    CHECK(looks > 3000);
    CHECK(signs / 1500.0 == doctest::Approx(1.0 / number("side_look_s")).epsilon(0.2));
}

TEST_CASE("наблюдательный узнаёт своего дальше рассеянного") {
    Stage stage;
    stage.map = make_flat_map(100.0f, 400.0f);
    stage.add({50, 120, 0}, Side::Ours);
    const auto knows = [&](float observation) {
        stage.character.observation = observation;
        const auto seen = stage.all<SeenFighter>(1000);
        REQUIRE_FALSE(seen.empty());
        return std::all_of(seen.begin(), seen.end(), [](const SeenFighter& each) { return each.side == Side::Ours && !each.looks_own; });
    };
    CHECK(knows(1.0f));
    CHECK_FALSE(knows(0.0f));
}

TEST_CASE("раненый и убитый издалека не отличаются от залёгшего") {
    for (const Condition truth : {Condition::Active, Condition::Incapacitated, Condition::Dead}) {
        for (const float distance : {8.0f, 60.0f}) {
            Stage stage;
            stage.add({50, 10 + distance, 0}, Side::Theirs, Stance::Prone).condition = truth;
            const auto seen = stage.all<SeenFighter>(8000);
            REQUIRE_FALSE(seen.empty());
            for (const SeenFighter& each : seen) {
                if (distance < 10.0f) CHECK(each.condition == truth);
                else CHECK_FALSE(each.condition.has_value());
            }
        }
    }
    Stage crawling;
    crawling.add({50, 70, 0}, Side::Theirs, Stance::Prone).velocity = {0.6f, 0, 0};
    for (const SeenFighter& each : crawling.all<SeenFighter>(4000)) CHECK(each.condition == Condition::Active);
}

TEST_CASE("место на глаз неточно, и ошибка названа честно") {
    Stage stage;
    const Vec3 truth = stage.add({50, 70, 0}).pose.position;
    const Vec3 eye = eye_position(catalog().body, stage.bodies[0].pose);
    double squares = 0.0, named = 0.0;
    const auto seen = stage.all<SeenFighter>(20000);
    REQUIRE(seen.size() > 100);
    for (const SeenFighter& each : seen) {
        const float off = length(each.position - truth);
        CHECK(off > 0.0f);
        CHECK(off <= 3.0f * each.position_error_m);
        // По ошибке нельзя вычислить настоящее расстояние: она считается от показавшегося.
        CHECK(each.position_error_m / seen[0].position_error_m == doctest::Approx(length(each.position - eye) / length(seen[0].position - eye)));
        named += each.position_error_m;
        squares += off * off;
    }
    CHECK(std::sqrt(squares / static_cast<double>(seen.size())) == doctest::Approx(named / static_cast<double>(seen.size())).epsilon(0.15));
}

TEST_CASE("за кем следит, того видит почти непрерывно") {
    Stage stage;
    stage.add({50, 70, 0});
    stage.remembers({1}, {50, 70, 0});
    const double following = static_cast<double>(stage.all<SeenFighter>(40).size());
    CHECK(following >= 3);
    stage.known = {};
    int lone = 0;
    for (std::uint64_t seed = 1; seed <= 100; ++seed) {
        stage.seed = seed;
        lone += static_cast<int>(stage.all<SeenFighter>(40).size());
    }
    CHECK(lone / 100.0 < following / 2);
}

TEST_CASE("следить сразу за всеми нельзя, чужие важнее своих") {
    Stage stage;
    const int friends = 10;
    for (int i = 0; i < friends; ++i) {
        const Vec3 place{40.0f + 2.0f * static_cast<float>(i), 40, 0};
        stage.add(place, Side::Ours);
        stage.remembers({static_cast<std::uint32_t>(i + 1)}, place);
        stage.known.contacts.back().side = Side::Ours;
    }
    stage.add({50, 70, 0});
    stage.remembers({friends + 1}, {50, 70, 0});
    std::vector<int> seen(friends + 2);
    for (std::uint64_t seed = 1; seed <= 100; ++seed) {
        stage.seed = seed;
        for (const SeenFighter& each : stage.all<SeenFighter>(40)) ++seen[each.subject.value().value];
    }
    // За две секунды того, за кем следят, видно раз шесть, остальных реже раза.
    CHECK(seen[friends + 1] > 300);
    int followed = 0;
    for (int i = 1; i <= friends; ++i) followed += seen[static_cast<std::size_t>(i)] > 300 ? 1 : 0;
    CHECK(followed == 3);
}

TEST_CASE("себя боец не видит") {
    Stage stage;
    stage.bodies[0].fired = true;
    CHECK(stage.all<SeenFighter>(1000).empty());
}

// --- Слух ---

TEST_CASE("направление звука неточно, и ошибка названа честно") {
    for (const SoundKind kind : {SoundKind::Shot, SoundKind::BulletCrack, SoundKind::Incoming, SoundKind::Explosion,
                                 SoundKind::Footsteps, SoundKind::Reload, SoundKind::Voice}) {
        Stage stage;
        const Vec3 origin{70, 40, 1.5f};
        stage.sounds = {{kind, origin, 1000.0f}};
        const auto heard = stage.all<HeardSound>(4000);
        REQUIRE(heard.size() == 4000);
        const Vec3 ear = eye_position(catalog().body, stage.bodies[0].pose);
        double squares = 0.0;
        for (const HeardSound& each : heard) {
            REQUIRE(length(each.direction) == doctest::Approx(1.0f));
            const float turn = std::remainder(std::atan2(each.direction.y, each.direction.x) - std::atan2(30.0f, 20.0f), 2 * pi);
            REQUIRE(std::abs(turn) <= worst * each.direction_error_rad);
            squares += turn * turn;
            const bool no_distance = kind == SoundKind::BulletCrack || kind == SoundKind::Incoming;
            REQUIRE(each.distance_m.has_value() == !no_distance);
            if (each.distance_m) {
                const float ratio = *each.distance_m / length(origin - ear);
                REQUIRE(ratio >= 0.499f);
                REQUIRE(ratio <= 2.001f);
            }
        }
        CHECK(std::sqrt(squares / 4000.0) == doctest::Approx(heard[0].direction_error_rad).epsilon(0.05));
    }
}

TEST_CASE("щелчки одной пули за шаг слышны как один, ближайший, а выстрелы не сливаются") {
    Stage stage;
    stage.sounds = {{SoundKind::BulletCrack, {50, 40, 1.5f}, 100.0f}, {SoundKind::BulletCrack, {52, 10, 1.5f}, 100.0f},
                    {SoundKind::BulletCrack, {50, 70, 1.5f}, 100.0f}, {SoundKind::Shot, {50, 60, 1}, 1000.0f},
                    {SoundKind::Shot, {50, 90, 1}, 1000.0f}};
    Vec3 mean;
    stage.play(500, [&](Tick, const std::vector<Percept>& percepts) {
        int cracks = 0, shots = 0;
        for (const Percept& p : percepts) {
            const auto* heard = std::get_if<HeardSound>(&p);
            if (!heard) continue;
            (heard->kind == SoundKind::BulletCrack ? cracks : shots)++;
            if (heard->kind == SoundKind::BulletCrack) mean = mean + heard->direction;
        }
        REQUIRE(cracks == 1);
        REQUIRE(shots == 2);
    });
    CHECK(mean.x > 3 * std::abs(mean.y));  // ближайший щёлкнул на востоке, остальные на севере
}

TEST_CASE("тихое вдали слышно не всегда, за пределом слышимости никогда") {
    const auto count = [](float distance, float hours_awake) {
        Stage stage;
        stage.sounds = {{SoundKind::Footsteps, {50, 10 + distance, 0}, 20.0f}};
        stage.state.hours_awake = hours_awake;
        return stage.all<HeardSound>(4000).size();
    };
    CHECK(count(5, 0) == 4000);
    CHECK(count(19, 0) < 2000);
    CHECK(count(19, 72) < count(19, 0));
    CHECK(count(21, 0) == 0);
}

TEST_CASE("звук прямо над ухом не ломает ответ") {
    Stage stage;
    stage.sounds = {{SoundKind::Explosion, eye_position(catalog().body, stage.bodies[0].pose), 100.0f}};
    for (const HeardSound& each : stage.all<HeardSound>(50)) CHECK(is_finite(each.direction));
}

TEST_CASE("ложные тревоги: только ночью и без сна, и от настоящих людей не зависят") {
    const auto alarms = [](float light, float hours_awake, Vec3 enemy) {
        Stage stage;
        stage.environment.light = light;
        stage.state.hours_awake = hours_awake;
        stage.wall(20, Material::Brick);
        stage.add(enemy);
        return stage.all<HeardSound>(48000);  // 40 минут
    };
    const auto tired = alarms(night, 30, {50, 40, 0}), moved = alarms(night, 30, {20, 80, 0});
    CHECK(tired.size() > 10);
    CHECK(alarms(night, 2, {50, 40, 0}).size() * 4 < tired.size());
    CHECK(alarms(1.0f, 30, {50, 40, 0}).empty());
    REQUIRE(tired.size() == moved.size());
    for (std::size_t i = 0; i < tired.size(); ++i) CHECK(tired[i].direction == moved[i].direction);
}

TEST_CASE("почувствовал пролёт и попадание: откуда, неточно") {
    Stage stage;
    stage.own_events = {NearMiss{{0}, {3}, {50, 10, 1}, {0, -1, 0}, 0.7f}, Hit{{0}, {4}, {0, -1, 0}, {}}, SelfAid{{0}, 0, 1.0f}};
    const auto felt = stage.all<FeltDanger>(1000);
    REQUIRE(felt.size() == 2000);
    double off = 0.0;
    for (const FeltDanger& each : felt) {
        CHECK((each.weapon == WeaponId{3} ? each.distance_m == 0.7f : each.distance_m == 0.0f));
        CHECK(each.direction_error_rad > 0.1f);
        off += angle(each.from_direction, {0, 1, 0});
    }
    CHECK(off / 2000.0 > 0.1);
    CHECK(off / 2000.0 < 1.0);
}

// --- Числа и нагрузка ---

TEST_CASE("неверные числа не принимаются") {
    const auto land = make_terrain(make_flat_map(25, 25));
    const auto with = [&](const char* name, double value) {
        ParameterTable changed = numbers();
        Parameter parameter = changed.at(name);
        parameter.value = value;
        changed.set(name, parameter);
        return make_perception(*land, catalog().body, changed);
    };
    CHECK_THROWS_AS(with("notice_200m_s", 1.0), std::invalid_argument);
    CHECK_THROWS_AS(with("blind_half_angle_deg", 30.0), std::invalid_argument);
    CHECK_THROWS_AS(with("full_sight_lux", 0.001), std::invalid_argument);
    CHECK_THROWS_AS(with("side_guess_m", 50.0), std::invalid_argument);
    CHECK_THROWS_AS(make_perception(*land, catalog().body, {}), std::out_of_range);
    CHECK_THROWS_AS(make_perception(*land, {}, numbers()), std::invalid_argument);
    CHECK(number("sight_limit_m") == 400.0f);
}

TEST_CASE("одинаковый вход даёт одинаковый ответ") {
    Stage stage;
    for (int i = 0; i < 20; ++i) stage.add({20.0f + 3.0f * static_cast<float>(i), 60, 0});
    const auto first = stage.all<SeenFighter>(200), second = stage.all<SeenFighter>(200);
    REQUIRE(first.size() == second.size());
    REQUIRE_FALSE(first.empty());
    for (std::size_t i = 0; i < first.size(); ++i) {
        CHECK(first[i].subject == second[i].subject);
        CHECK(first[i].position == second[i].position);
    }
}

TEST_CASE("число лучей растёт как число бойцов, а не как квадрат") {
    // Плотность людей одна и та же, растёт только карта. Ночь: дальних не видно.
    const auto rays_per_step = [](int side) {
        const float size = 25.0f * static_cast<float>(side);
        CountingTerrain land(make_flat_map(size, size));
        const auto senses = make_perception(land, catalog().body, numbers());
        std::vector<Body> bodies;
        for (int y = 0; y < side * 3; ++y) {
            for (int x = 0; x < side * 3; ++x) {
                Body body;
                body.id = {static_cast<std::uint32_t>(bodies.size())};
                body.pose.position = {4.0f + 8.0f * static_cast<float>(x), 4.0f + 8.0f * static_cast<float>(y), 0};
                bodies.push_back(body);
            }
        }
        SpatialIndex nearby;
        nearby.rebuild(bodies, 10.0f);
        constexpr int ticks = 20;
        for (Tick tick = 1; tick <= ticks; ++tick) {
            for (const Body& body : bodies) {
                senses->observe({{tick, 20}, RandomSource(1, tick).stream(RandomUse::Perception, body.id),
                                 {bodies, nearby, {night}}, body, {}, {}, {}, {}});
            }
        }
        return static_cast<double>(land.rays) / ticks / static_cast<double>(bodies.size());
    };
    const double small = rays_per_step(4), large = rays_per_step(8);  // 144 и 576 бойцов
    CHECK(small > 0.0);
    CHECK(large < 1.5 * small);
}
