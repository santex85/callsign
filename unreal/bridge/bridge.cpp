#include "callsign_bridge.h"

#include <sys/resource.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstring>
#include <exception>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "big_battle.hpp"
#include "bridge_clock.hpp"
#include "callsign/app/assemble.hpp"
#include "callsign/loop/battle.hpp"
#include "timed_parts.hpp"

using namespace callsign;
using Time = BridgeClock::Time;

namespace {

thread_local std::string last_error;

struct Snapshot {
    Tick tick = 0;
    Time::time_point ready{};
    std::vector<callsign_fighter> before;
    std::vector<callsign_fighter> now;
    std::vector<callsign_bullet> flying;
};

double seconds_between(Time::time_point from, Time::time_point to) { return std::chrono::duration<double>(to - from).count(); }

void copy3(Vec3 from, float (&to)[3]) {
    to[0] = from.x;
    to[1] = from.y;
    to[2] = from.z;
}

}  // namespace

struct callsign_battle {
    Catalog catalog;
    BattleSetup setup;
    std::unique_ptr<Battle> battle;
    std::unique_ptr<BridgeClock> clock;
    Tick last_tick = 0;

    // Общее для двух потоков, под mutex.
    std::mutex mutex;
    bool no_pauses = false;
    Snapshot fresh;
    std::vector<callsign_step> steps;
    std::condition_variable wake;
    bool stop = false;

    std::atomic<int> finished{0};
    std::thread runner;

    // Только поток Unreal.
    Snapshot shown;
    std::vector<float> positions;
    std::vector<float> normals;
    std::vector<std::uint32_t> triangles;

    ~callsign_battle() {
        {
            const std::lock_guard lock(mutex);
            stop = true;
        }
        wake.notify_all();
        if (runner.joinable()) runner.join();
    }

    std::vector<callsign_fighter> fighters() const {
        std::vector<callsign_fighter> out;
        out.reserve(battle->bodies().size());
        for (const Body& body : battle->bodies()) {
            const BodyShape& shape = catalog.body.at(body.pose);
            callsign_fighter f{};
            copy3(body.pose.position, f.position);
            f.facing_rad = body.pose.facing_rad;
            f.half_length_m = shape.half_length_m;
            f.half_width_m = shape.half_width_m;
            f.top_m = shape.top_m;
            f.muzzle_m = shape.muzzle_m;
            f.side = body.side == Side::Ours ? 0 : 1;
            f.active = body.condition == Condition::Active ? 1 : 0;
            out.push_back(f);
        }
        return out;
    }

    std::vector<callsign_bullet> bullets() const {
        std::vector<callsign_bullet> out;
        for (const Projectile& p : battle->projectiles().flying) {
            callsign_bullet b{};
            copy3(p.position, b.position);
            copy3(p.velocity, b.velocity);
            out.push_back(b);
        }
        return out;
    }

    // Шаг k должен закончиться не позже чем через k * 50 мс после начала. Отстал: догоняет без пауз, шаги не пропускает.
    void run() {
        try {
            const auto tick_length = std::chrono::duration_cast<Time::duration>(std::chrono::duration<double>(battle->clock().dt()));
            const auto began = clock->now();
            for (Tick tick = 1; tick <= last_tick; ++tick) {
                {
                    std::unique_lock lock(mutex);
                    const auto due = no_pauses ? began : began + tick_length * (tick - 1);
                    if (clock->wait(wake, lock, due, stop)) break;
                }
                const auto started = clock->now();
                battle->step();
                const auto ended = clock->now();

                // Всё ниже в время шага не входит.
                callsign_step step{};
                step.tick = tick;
                step.step_ms = seconds_between(started, ended) * 1000.0;
                step.late_ms = std::max(0.0, seconds_between(began + tick_length * tick, ended) * 1000.0);
                step.ended_s = seconds_between(began, ended);
                auto now = fighters();
                auto flying = bullets();
                for (const callsign_fighter& f : now) step.active += f.active;
                if (tick % battle->clock().ticks_per_second == 0 || tick == last_tick) step.digest = battle->digest();

                const std::lock_guard lock(mutex);
                fresh.tick = tick;
                fresh.ready = clock->now();
                fresh.before = std::exchange(fresh.now, std::move(now));
                fresh.flying = std::move(flying);
                steps.push_back(step);
            }
            battle->finish();
            finished = 1;
        } catch (const std::exception&) {
            finished = 2;
        }
    }
};

callsign_battle* open_battle(const callsign_wish& wish, std::unique_ptr<BridgeClock> clock) {
    try {
        if (wish.seconds < 1.0) throw std::invalid_argument("бой должен длиться хотя бы секунду");
        auto b = std::make_unique<callsign_battle>();
        b->clock = std::move(clock);
        const std::filesystem::path data_dir = wish.data_dir;
        b->catalog = make_data_loader()->load_catalog(data_dir);
        if (wish.kind > 2) throw std::invalid_argument("неизвестный вид боя");
        const bool heavy = wish.kind == 1, volleys = wish.kind == 2;
        scale::BigBattle big;  // тот же бой, что у callsign_measure, поэтому отпечатки можно сверять
        big.per_side = wish.per_side;
        big.ground = scale::Ground::Copies;
        big.seconds = wish.seconds;
        if (!heavy) big.shots_per_minute = 0;
        b->setup = scale::make_big_battle(big, b->catalog, data_dir);
        Parts parts = assemble_parts({b->setup.map, b->catalog, data_dir, {}});
        if (volleys) parts = scale::with_volleys(std::move(parts), b->setup.fighters.front().loadout.weapon);
        if (heavy || volleys) parts = scale::without_losses(std::move(parts));
        b->no_pauses = wish.no_pauses != 0;
        LoopSettings settings;
        settings.threads = wish.threads;
        b->battle = std::make_unique<Battle>(b->setup, std::move(parts), b->catalog, settings);
        b->last_tick = std::llround(wish.seconds * settings.ticks_per_second);
        b->fresh.ready = b->clock->now();
        b->fresh.now = b->fighters();
        b->fresh.before = b->fresh.now;
        b->shown = b->fresh;
        return b.release();
    } catch (const std::exception& error) {
        last_error = error.what();
        return nullptr;
    }
}

namespace {

callsign_battle* open(const callsign_wish* wish) { return open_battle(*wish, std::make_unique<BridgeClock>()); }

void close(callsign_battle* battle) { delete battle; }

const char* error_text() { return last_error.c_str(); }

void info(const callsign_battle* b, callsign_info* out) {
    const MapDesc& map = b->setup.map;
    *out = {map.width_m(), map.depth_m(), map.cell_m, static_cast<std::uint32_t>(map.tiles_x), static_cast<std::uint32_t>(map.tiles_y),
            static_cast<std::uint32_t>(map.obstacles.size()), static_cast<std::uint32_t>(b->setup.fighters.size()), b->battle->threads()};
}

void obstacle(const callsign_battle* b, std::uint32_t index, callsign_obstacle* out) {
    *out = {};
    if (index >= b->setup.map.obstacles.size()) return;
    const Obstacle& o = b->setup.map.obstacles[index];
    copy3(o.min, out->min);
    copy3(o.max, out->max);
    out->material = static_cast<std::uint32_t>(o.material);
}

// Высота клетки по всей карте, за краем ближайшая.
float cell_height(const MapDesc& map, int x, int y) {
    x = std::clamp(x, 0, map.tiles_x * map.tile_cells - 1);
    y = std::clamp(y, 0, map.tiles_y * map.tile_cells - 1);
    const MapTile& tile = map.tiles[static_cast<std::size_t>(y / map.tile_cells * map.tiles_x + x / map.tile_cells)];
    return tile.heights[static_cast<std::size_t>(y % map.tile_cells * map.tile_cells + x % map.tile_cells)];
}

// Вершины стоят в центрах клеток, край участка общий с соседом. Поэтому стенка окопа на картинке наклонная, шириной в клетку,
// а в расчёте отвесная: для замера скорости это неважно.
int ground(callsign_battle* b, std::uint32_t tile_x, std::uint32_t tile_y, std::uint32_t step_cells, callsign_ground* out) {
    try {
        const MapDesc& map = b->setup.map;
        const int step = static_cast<int>(step_cells);
        if (tile_x >= static_cast<std::uint32_t>(map.tiles_x) || tile_y >= static_cast<std::uint32_t>(map.tiles_y)) {
            throw std::invalid_argument("нет такого участка земли");
        }
        if (step_cells == 0 || step_cells > static_cast<std::uint32_t>(map.tile_cells) || map.tile_cells % step != 0) {
            throw std::invalid_argument("участок не делится на такие шаги");
        }
        const int side = map.tile_cells / step + 1;
        const int x0 = static_cast<int>(tile_x) * map.tile_cells;
        const int y0 = static_cast<int>(tile_y) * map.tile_cells;
        b->positions.clear();
        b->normals.clear();
        b->triangles.clear();
        std::uint64_t hash = 14695981039346656037ull;
        const auto mix = [&hash](float value) {
            std::uint32_t bits = 0;
            std::memcpy(&bits, &value, sizeof(bits));
            hash = (hash ^ bits) * 1099511628211ull;
        };
        const float spacing = map.cell_m * static_cast<float>(step);
        for (int j = 0; j < side; ++j) {
            for (int i = 0; i < side; ++i) {
                const int x = x0 + i * step;
                const int y = y0 + j * step;
                const float height = cell_height(map, x, y);
                const Vec3 slope{cell_height(map, x - step, y) - cell_height(map, x + step, y),
                                 cell_height(map, x, y - step) - cell_height(map, x, y + step), 2.0f * spacing};
                const Vec3 normal = slope * (1.0f / length(slope));
                b->positions.insert(b->positions.end(), {static_cast<float>(i) * spacing, static_cast<float>(j) * spacing, height});
                b->normals.insert(b->normals.end(), {normal.x, normal.y, normal.z});
                mix(height);
                mix(normal.x);
                mix(normal.y);
            }
        }
        for (int j = 0; j + 1 < side; ++j) {
            for (int i = 0; i + 1 < side; ++i) {
                const auto a = static_cast<std::uint32_t>(j * side + i);
                const std::uint32_t right = a + 1;
                const std::uint32_t up = a + static_cast<std::uint32_t>(side);
                b->triangles.insert(b->triangles.end(), {a, right, up, right, up + 1, up});
            }
        }
        *out = {};
        out->vertices = static_cast<std::uint32_t>(b->positions.size() / 3);
        out->indices = static_cast<std::uint32_t>(b->triangles.size());
        out->positions = b->positions.data();
        out->normals = b->normals.data();
        out->triangles = b->triangles.data();
        out->same_shape = hash;
        out->origin[0] = (static_cast<float>(x0) + 0.5f) * map.cell_m;
        out->origin[1] = (static_cast<float>(y0) + 0.5f) * map.cell_m;
        return 1;
    } catch (const std::exception& error) {
        last_error = error.what();
        return 0;
    }
}

void start(callsign_battle* b) {
    if (!b->runner.joinable()) b->runner = std::thread([b] { b->run(); });
}

void look(callsign_battle* b, callsign_view* out) {
    Snapshot& s = b->shown;
    {
        const std::lock_guard lock(b->mutex);
        if (b->fresh.tick != s.tick) s = b->fresh;
    }
    *out = {};
    out->tick = s.tick;
    out->age_s = seconds_between(s.ready, b->clock->now());
    out->fighters = static_cast<std::uint32_t>(s.now.size());
    out->bullets = static_cast<std::uint32_t>(s.flying.size());
    out->before = s.before.data();
    out->now = s.now.data();
    out->flying = s.flying.data();
}

std::uint32_t take_steps(callsign_battle* b, callsign_step* out, std::uint32_t room) {
    const std::lock_guard lock(b->mutex);
    const auto count = std::min<std::size_t>(room, b->steps.size());
    std::copy_n(b->steps.begin(), count, out);
    b->steps.erase(b->steps.begin(), b->steps.begin() + static_cast<std::ptrdiff_t>(count));
    return static_cast<std::uint32_t>(count);
}

int finished(const callsign_battle* b) { return b->finished; }

double process_cpu_s() {
    rusage usage{};
    getrusage(RUSAGE_SELF, &usage);
    const auto seconds = [](const timeval& t) { return static_cast<double>(t.tv_sec) + static_cast<double>(t.tv_usec) / 1e6; };
    return seconds(usage.ru_utime) + seconds(usage.ru_stime);
}

}  // namespace

extern "C" const callsign_bridge* callsign_get_bridge(void) {
    static const callsign_bridge bridge{CALLSIGN_BRIDGE_VERSION, open, close, error_text, info, obstacle, ground,
                                        start, look, take_steps, finished, process_cpu_s};
    return &bridge;
}
