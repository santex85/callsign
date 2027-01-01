// Осветительная мина: событие и свет с местом и временем.

#include <cstdint>
#include <limits>
#include <memory>
#include <stdexcept>
#include <variant>
#include <vector>

#include "callsign/loop/battle.hpp"
#include "doctest/doctest.h"
#include "lively_parts.hpp"

using namespace callsign;

namespace {

Catalog catalog_with_flare() {
    Catalog catalog = lively::make_catalog();
    FlareType type;
    type.name = "пример";
    type.numbers.set("burn_time_s", {2.0, 2.0, 2.0, Provenance::Provisional, "пример"});
    type.numbers.set("descent_mps", {4.0, 4.0, 4.0, Provenance::Provisional, "пример"});
    type.numbers.set("intensity_cd", {1000.0, 1000.0, 1000.0, Provenance::Provisional, "пример"});
    catalog.flares.push_back(type);
    return catalog;
}

BattleSetup setup_with(std::vector<ScriptedFlare> flares) {
    BattleSetup setup = lively::make_setup(16, 5);
    setup.scripted_flares = std::move(flares);
    return setup;
}

// Что зрение бойца 0 получило на каждом шаге.
struct Eyes final : Perception {
    std::vector<std::vector<Flare>>* seen;
    std::vector<Percept> observe(const PerceptionInput& in) const override {
        if (in.self.id.value == 0) seen->emplace_back(in.world.flares.begin(), in.world.flares.end());
        return {};
    }
};

int count_lit(const Battle& battle) {
    int count = 0;
    for (const Event& event : battle.events()) count += std::holds_alternative<FlareLit>(event.body) ? 1 : 0;
    return count;
}

std::vector<std::uint64_t> history(unsigned threads, std::vector<ScriptedFlare> flares) {
    LoopSettings settings;
    settings.threads = threads;
    Battle battle(setup_with(std::move(flares)), lively::make_parts(), catalog_with_flare(), settings);
    std::vector<std::uint64_t> result;
    for (int i = 0; i < 40; ++i) {
        battle.step();
        result.push_back(battle.digest());
    }
    return result;
}

}  // namespace

TEST_CASE("мина загорается в своём месте и в своё время, опускается и гаснет") {
    std::vector<std::vector<Flare>> seen;
    auto parts = lively::make_parts();
    auto eyes = std::make_unique<Eyes>();
    eyes->seen = &seen;
    parts.perception = std::move(eyes);
    const Vec3 place{30, 40, 300};
    Battle battle(setup_with({{10, {0}, place}}), std::move(parts), catalog_with_flare(), {});

    for (int tick = 1; tick <= 60; ++tick) {
        battle.step();
        CHECK(count_lit(battle) == (tick == 10 ? 1 : 0));
        for (const Event& event : battle.events()) {
            if (const auto* lit = std::get_if<FlareLit>(&event.body)) {
                CHECK(lit->position == place);
                CHECK(lit->type == FlareTypeId{0});
                CHECK_FALSE(event.cause.has_value());
            }
        }
    }
    // На шаге N боец видит мир после шага N-1. Горит 2 с, то есть 40 шагов: после шагов 10..49.
    REQUIRE(seen.size() == 60);
    for (std::size_t tick = 1; tick <= 60; ++tick) {
        INFO("шаг ", tick);
        CHECK(seen[tick - 1].size() == (tick >= 11 && tick <= 50 ? 1u : 0u));
    }
    CHECK(seen[10][0].position == place);
    CHECK(seen[10][0].age_s == 0.0f);
    CHECK(seen[10][0].intensity_cd == 1000.0f);
    // Через секунду факел на 4 м ниже.
    CHECK(seen[30][0].position == Vec3{30, 40, 296});
    CHECK(seen[30][0].age_s == 1.0f);
}

TEST_CASE("несколько мин: порядок в сценарии не важен, горят вместе") {
    Battle battle(setup_with({{20, {0}, {2, 0, 300}}, {5, {0}, {1, 0, 300}}, {20, {0}, {3, 0, 300}}}), lively::make_parts(),
                  catalog_with_flare(), {});
    std::vector<float> order;
    for (int i = 0; i < 20; ++i) {
        battle.step();
        for (const Event& event : battle.events()) {
            if (const auto* lit = std::get_if<FlareLit>(&event.body)) order.push_back(lit->position.x);
        }
    }
    CHECK(order == std::vector{1.0f, 2.0f, 3.0f});
}

TEST_CASE("бой с миной повторяется при любом числе потоков") {
    const std::vector<ScriptedFlare> flares{{10, {0}, {30, 40, 300}}};
    const auto one = history(1, flares);
    CHECK(one == history(1, flares));
    CHECK(one == history(4, flares));
    const auto dark = history(1, {});
    CHECK(one[8] == dark[8]);
    CHECK(one[9] != dark[9]);
}

TEST_CASE("неверная мина в сценарии отвергается до боя") {
    const auto make = [](ScriptedFlare flare) { Battle(setup_with({flare}), lively::make_parts(), catalog_with_flare(), {}); };
    CHECK_THROWS_AS(make({0, {0}, {0, 0, 300}}), std::invalid_argument);
    CHECK_THROWS_AS(make({1, {1}, {0, 0, 300}}), std::invalid_argument);
    CHECK_THROWS_AS(make({1, {0}, {0, 0, std::numeric_limits<float>::infinity()}}), std::invalid_argument);
    // Опустится на 8 м. Земля в проверках на нулевой высоте.
    CHECK_THROWS_AS(make({1, {0}, {5, 5, 7.9f}}), std::invalid_argument);
    CHECK_THROWS_AS(make({1, {0}, {-500, 5, 7.9f}}), std::invalid_argument);  // за краем карты
    CHECK_NOTHROW(make({1, {0}, {5, 5, 8}}));
}

TEST_CASE("мина без нужного числа отвергается до боя, даже если в сценарии её нет") {
    for (const char* missing : {"burn_time_s", "descent_mps", "intensity_cd"}) {
        CAPTURE(missing);
        Catalog catalog = catalog_with_flare();
        ParameterTable numbers;
        for (const auto& [name, number] : catalog.flares[0].numbers.all()) {
            if (name != missing) numbers.set(name, number);
        }
        catalog.flares[0].numbers = numbers;
        CHECK_THROWS_AS(Battle(setup_with({}), lively::make_parts(), catalog, {}), std::invalid_argument);
    }
}
