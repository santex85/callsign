#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <thread>
#include <utility>
#include <vector>

#include "big_battle.hpp"
#include "bridge_clock.hpp"
#include "callsign/app/assemble.hpp"
#include "callsign/loop/battle.hpp"
#include "callsign/terrain/terrain.hpp"
#include "callsign_bridge.h"
#include "doctest/doctest.h"
#include "timed_parts.hpp"

using namespace callsign;

namespace {

const callsign_bridge& bridge = *callsign_get_bridge();

// Часы без настоящего времени: ждать не заставляют, а каждый взгляд на них стоит миллисекунду.
// Если задано число шагов, после них бой стоит, пока его не остановят.
struct FakeClock final : BridgeClock {
    explicit FakeClock(int steps = -1) : steps_left(steps) {}
    Time::time_point now() override { return Time::time_point(std::chrono::milliseconds(++ms)); }
    bool wait(std::condition_variable& wake, std::unique_lock<std::mutex>& lock, Time::time_point due, const bool& stop) override {
        if (steps_left-- == 0) wake.wait(lock, [&stop] { return stop; });
        ms = std::max(ms.load(), std::chrono::ceil<std::chrono::milliseconds>(due.time_since_epoch()).count());
        return stop;
    }
    int steps_left;
    std::atomic<std::chrono::milliseconds::rep> ms = 0;
};

struct Opened {
    explicit Opened(const callsign_wish& wish) : battle(bridge.open(&wish)) {}
    Opened(const callsign_wish& wish, std::unique_ptr<BridgeClock> clock) : battle(open_battle(wish, std::move(clock))) {}
    ~Opened() { bridge.close(battle); }
    Opened(const Opened&) = delete;
    Opened& operator=(const Opened&) = delete;
    callsign_battle* battle;
};

callsign_wish small(double seconds, std::uint32_t kind = 0) { return {CALLSIGN_DATA_DIR, 20, 2, kind, seconds, 0}; }

std::vector<callsign_step> wait_for_end(callsign_battle* battle) {
    bridge.start(battle);
    while (bridge.finished(battle) == 0) std::this_thread::sleep_for(std::chrono::milliseconds(5));
    std::vector<callsign_step> steps(1000);
    steps.resize(bridge.take_steps(battle, steps.data(), 1000));
    return steps;
}

}  // namespace

TEST_CASE("бой через границу тот же, что и без неё") {
    const Opened opened(small(2.0));
    REQUIRE(opened.battle != nullptr);
    const auto steps = wait_for_end(opened.battle);
    CHECK(bridge.finished(opened.battle) == 1);
    REQUIRE(steps.size() == 40);

    const Catalog catalog = make_data_loader()->load_catalog(CALLSIGN_DATA_DIR);
    scale::BigBattle big;
    big.per_side = 20;
    big.ground = scale::Ground::Copies;
    big.shots_per_minute = 0;
    const BattleSetup setup = scale::make_big_battle(big, catalog, CALLSIGN_DATA_DIR);
    Battle plain(setup, assemble_parts({setup.map, catalog, CALLSIGN_DATA_DIR, {}}), catalog, {});
    for (const callsign_step& step : steps) {
        plain.step();
        CHECK(step.tick == plain.clock().tick);
        if (step.tick % 20 == 0) CHECK(step.digest == plain.digest());
        else CHECK(step.digest == 0);
    }

    callsign_view view{};
    bridge.look(opened.battle, &view);
    CHECK(view.tick == 40);
    REQUIRE(view.fighters == plain.bodies().size());
    for (std::size_t i = 0; i < view.fighters; ++i) {
        const Body& body = plain.bodies()[i];
        CHECK(view.now[i].position[0] == body.pose.position.x);
        CHECK(view.now[i].position[1] == body.pose.position.y);
        CHECK(view.now[i].top_m == catalog.body.at(body.pose).top_m);
        CHECK(view.now[i].side == (body.side == Side::Ours ? 0u : 1u));
    }
}

TEST_CASE("бой идёт по часам, а не так быстро, как может") {
    const Opened opened(small(1.0), std::make_unique<FakeClock>());
    REQUIRE(opened.battle != nullptr);
    const auto steps = wait_for_end(opened.battle);
    REQUIRE(steps.size() == 20);
    // Последний шаг начинается не раньше чем через 19 * 50 мс.
    CHECK(steps.back().ended_s >= 0.95);
    for (const callsign_step& step : steps) {
        const double late = step.ended_s * 1000.0 - 50.0 * static_cast<double>(step.tick);
        CHECK(step.late_ms == doctest::Approx(std::max(0.0, late)).epsilon(0.001));
    }
}

TEST_CASE("в тяжёлом бою стреляют и никто не выбывает") {
    const Opened opened(small(2.0, 1));
    REQUIRE(opened.battle != nullptr);
    for (const callsign_step& step : wait_for_end(opened.battle)) CHECK(step.active == 40);
}

TEST_CASE("залпы те же, что в замере ядра, и без пауз бой тот же") {
    callsign_wish wish = small(5.0, 2);
    wish.no_pauses = 1;
    const Opened opened(wish);
    REQUIRE(opened.battle != nullptr);
    const auto steps = wait_for_end(opened.battle);
    REQUIRE(steps.size() == 100);

    const Catalog catalog = make_data_loader()->load_catalog(CALLSIGN_DATA_DIR);
    scale::BigBattle big;
    big.per_side = 20;
    big.ground = scale::Ground::Copies;
    big.shots_per_minute = 0;
    const BattleSetup setup = scale::make_big_battle(big, catalog, CALLSIGN_DATA_DIR);
    Parts parts = assemble_parts({setup.map, catalog, CALLSIGN_DATA_DIR, {}});
    parts = scale::without_losses(scale::with_volleys(std::move(parts), setup.fighters.front().loadout.weapon));
    Battle plain(setup, std::move(parts), catalog, {});
    for (const callsign_step& step : steps) {
        plain.step();
        CHECK(step.active == 40);
        if (step.tick % 20 == 0) CHECK(step.digest == plain.digest());
    }
}

TEST_CASE("настоящие часы ждут своего времени, а остановки слушаются сразу") {
    BridgeClock clock;
    std::mutex mutex;
    std::condition_variable wake;
    std::unique_lock lock(mutex);
    bool stop = false;
    const auto due = clock.now() + std::chrono::milliseconds(20);
    CHECK_FALSE(clock.wait(wake, lock, due, stop));
    CHECK(clock.now() >= due);
    stop = true;
    CHECK(clock.wait(wake, lock, clock.now() + std::chrono::hours(1), stop));
}

TEST_CASE("без пауз бой не ждёт часов") {
    callsign_wish wish = small(3.0);
    wish.per_side = 2;
    wish.no_pauses = 1;
    const Opened opened(wish, std::make_unique<FakeClock>());
    REQUIRE(opened.battle != nullptr);
    const auto steps = wait_for_end(opened.battle);
    REQUIRE(steps.size() == 60);
    CHECK(steps.back().ended_s < 2.95);  // с паузами последний шаг раньше не начался бы
}

TEST_CASE("закрыть можно и посреди боя") {
    const Opened opened(small(60.0), std::make_unique<FakeClock>(3));
    REQUIRE(opened.battle != nullptr);
    bridge.start(opened.battle);
    callsign_view view{};
    while (view.tick < 3 && bridge.finished(opened.battle) == 0) {
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
        bridge.look(opened.battle, &view);
    }
    CHECK(view.fighters == 40);
    CHECK(bridge.finished(opened.battle) == 0);
}

TEST_CASE("до пуска бой стоит на начале") {
    const Opened opened(small(1.0));
    REQUIRE(opened.battle != nullptr);
    callsign_view view{};
    bridge.look(opened.battle, &view);
    CHECK(view.tick == 0);
    CHECK(view.fighters == 40);
    callsign_step step{};
    CHECK(bridge.take_steps(opened.battle, &step, 1) == 0);
}

TEST_CASE("земля: высоты настоящие, края участков сходятся, смотрит вверх") {
    const Opened opened(small(1.0));
    REQUIRE(opened.battle != nullptr);
    callsign_info info{};
    bridge.info(opened.battle, &info);
    REQUIRE(info.tiles_x >= 2);

    const Catalog catalog = make_data_loader()->load_catalog(CALLSIGN_DATA_DIR);
    scale::BigBattle big;
    big.per_side = 20;
    big.ground = scale::Ground::Copies;
    const auto land = make_terrain(scale::make_big_battle(big, catalog, CALLSIGN_DATA_DIR).map);

    std::set<std::uint64_t> shapes;
    float deepest = 0.0f;
    for (const std::uint32_t step : {1u, 2u, 4u, 10u}) {
        std::map<std::pair<float, float>, float> seen;  // общие вершины соседей
        for (std::uint32_t y = 0; y < info.tiles_y; ++y) {
            for (std::uint32_t x = 0; x < info.tiles_x; ++x) {
                callsign_ground g{};
                REQUIRE(bridge.ground(opened.battle, x, y, step, &g) == 1);
                const std::uint32_t cells = 100 / step;
                CHECK(g.vertices == (cells + 1) * (cells + 1));
                CHECK(g.indices == cells * cells * 6);
                if (step == 1) shapes.insert(g.same_shape);
                bool heights = true, edges = true, up = true;
                for (std::uint32_t v = 0; v < g.vertices; ++v) {
                    const float px = g.origin[0] + g.positions[v * 3];
                    const float py = g.origin[1] + g.positions[v * 3 + 1];
                    const float pz = g.positions[v * 3 + 2];
                    deepest = std::min(deepest, pz);
                    if (px < info.width_m && py < info.depth_m) heights = heights && pz == land->height_at({px, py});
                    const auto [place, fresh] = seen.try_emplace({px, py}, pz);
                    edges = edges && (fresh || place->second == pz);
                    up = up && g.normals[v * 3 + 2] > 0.0f;
                }
                for (std::uint32_t t = 0; t < g.indices; t += 3) {
                    const float* a = g.positions + g.triangles[t] * 3;
                    const float* b = g.positions + g.triangles[t + 1] * 3;
                    const float* c = g.positions + g.triangles[t + 2] * 3;
                    up = up && (b[0] - a[0]) * (c[1] - a[1]) - (b[1] - a[1]) * (c[0] - a[0]) > 0.0f;
                }
                CHECK(heights);
                CHECK(edges);
                CHECK(up);
            }
        }
    }
    CHECK(deepest < -1.0f);                              // окопы на месте
    CHECK(shapes.size() < info.tiles_x * info.tiles_y);  // повторённая карта: одинаковые участки узнаются
    CHECK(shapes.size() > 8);

    callsign_ground g{};
    CHECK(bridge.ground(opened.battle, 0, 0, 3, &g) == 0);
    CHECK(bridge.ground(opened.battle, info.tiles_x, 0, 1, &g) == 0);
}

TEST_CASE("ошибка возвращается текстом") {
    const callsign_wish wrong{"/нет/такой/папки", 20, 1, 0, 1.0, 0};
    CHECK(bridge.open(&wrong) == nullptr);
    CHECK(std::string(bridge.last_error()) != "");
}
