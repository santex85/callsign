#pragma once

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "callsign/actions/actions.hpp"
#include "callsign/data/loader.hpp"
#include "callsign/terrain/terrain.hpp"
#include "doctest/doctest.h"

// Двор: один боец, земля и заданный проверкой путь. Остального боя нет.
namespace yard {

using namespace callsign;

inline const Catalog& catalog() {
    static const Catalog all = make_data()->load_catalog(CALLSIGN_DATA_DIR);
    return all;
}
inline const ParameterTable& numbers() {
    static const ParameterTable all =
        make_data()->load_parameters(std::filesystem::path(CALLSIGN_DATA_DIR) / "actions" / "actions.toml");
    return all;
}
inline float number(const char* name) { return static_cast<float>(numbers().at(name).value); }

inline WeaponId weapon(const std::string& name) {
    for (std::uint32_t i = 0; i < catalog().weapons.size(); ++i) {
        if (catalog().weapons[i].name == name) return {i};
    }
    throw std::invalid_argument("нет оружия " + name);
}

inline void set_height(MapDesc& map, float x0, float y0, float x1, float y1, float height) {
    for (MapTile& tile : map.tiles) {
        for (int i = 0; i < map.tile_cells * map.tile_cells; ++i) {
            const float x = (static_cast<float>(tile.x * map.tile_cells + i % map.tile_cells) + 0.5f) * map.cell_m;
            const float y = (static_cast<float>(tile.y * map.tile_cells + i / map.tile_cells) + 0.5f) * map.cell_m;
            if (x > x0 && x < x1 && y > y0 && y < y1) tile.heights[static_cast<std::size_t>(i)] = height;
        }
    }
}

// Окоп с запада на восток, враг на севере: ров y 20-21 глубиной 1,1 м, бруствер y 21-21,5. Боец стоит в (50; 20,5).
inline MapDesc trench_map() {
    MapDesc map = make_flat_map(100.0f, 100.0f);
    set_height(map, 30, 21, 70, 21.5f, 0.55f);
    set_height(map, 30, 20, 70, 21, -1.1f);
    return map;
}
inline constexpr Vec3 kPost{50.0f, 20.5f, -1.1f};
inline constexpr float kNorth = 1.57079633f;

// Прямо к цели, если проверка не задала другого.
struct Guide final : Navigation {
    std::optional<std::vector<Vec3>> route;
    bool blocked = false;
    mutable int asked = 0;
    std::optional<std::vector<Vec3>> find_path(const PathQuery& query) const override {
        ++asked;
        if (blocked) return std::nullopt;
        return route ? route : std::vector<Vec3>{query.to};
    }
    std::vector<CoverSpot> find_cover(const CoverQuery&) const override { return {}; }
};

struct Yard {
    explicit Yard(const MapDesc& map = make_flat_map(100.0f, 100.0f), std::uint64_t battle_seed = 1)
        : terrain(make_terrain(map)), actions(make_actions(*terrain, guide, catalog(), numbers())), seed(battle_seed) {
        body.id = {0};
        body.loadout = {weapon("АК-74"), 30, 120, weapon("РГД-5"), 2, 2};
        body.pose = {{50, 20, 0}, kNorth, Stance::Standing, false};
    }

    Yard(const Yard&) = delete;  // actions ссылается на guide внутри

    void order(Action action) {
        was_interrupted = progress.phase == ActionPhase::Running;
        if (was_interrupted) {
            interrupted = progress;
            interrupted.phase = ActionPhase::Interrupted;
        }
        progress = {action, ActionPhase::Running, 0.0f, {}, 0};
    }

    void step() {
        ++clock.tick;
        ActionResult result = actions->advance({clock, RandomSource(seed, clock.tick).stream(RandomUse::Actions, body.id), body, character,
                                                state, progress, was_interrupted ? &interrupted : nullptr});
        was_interrupted = false;
        moved = length(result.pose.position - body.pose.position);
        body.pose = result.pose;
        body.loadout = result.loadout;
        progress = std::move(result.progress);
        for (const Launch& launch : result.launches) launches.push_back({clock.tick, launch});
        for (const EventBody& event : result.events) events.push_back(event);
    }

    // Сколько секунд заняло. watch зовётся после каждого шага.
    float run(Action action, float limit_s = 120.0f, const std::function<void()>& watch = [] {}) {
        order(action);
        const Tick start = clock.tick;
        while (progress.phase == ActionPhase::Running && seconds_since(start) < limit_s) {
            step();
            watch();
        }
        return seconds_since(start);
    }
    void wait_for(float seconds) {
        for (int i = 0; i < std::lround(seconds * 20.0f); ++i) step();
    }
    float seconds_since(Tick start) const { return static_cast<float>(clock.tick - start) * clock.dt(); }

    template <class Kind>
    int count(const std::function<bool(const Kind&)>& fits = [](const Kind&) { return true; }) const {
        return static_cast<int>(std::count_if(events.begin(), events.end(), [&](const EventBody& e) {
            const auto* kind = std::get_if<Kind>(&e);
            return kind && fits(*kind);
        }));
    }

    Guide guide;
    std::unique_ptr<Terrain> terrain;
    std::unique_ptr<Actions> actions;
    std::uint64_t seed;
    Clock clock;
    Body body;
    Character character;
    FighterState state;
    ActionProgress progress;
    ActionProgress interrupted;
    bool was_interrupted = false;
    std::vector<std::pair<Tick, Launch>> launches;
    std::vector<EventBody> events;
    float moved = 0.0f;
};

}  // namespace yard
