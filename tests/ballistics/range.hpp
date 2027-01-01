#pragma once

#include <filesystem>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "callsign/ballistics/ballistics.hpp"
#include "callsign/contracts/digest.hpp"
#include "callsign/data/loader.hpp"
#include "callsign/terrain/terrain.hpp"
#include "doctest/doctest.h"

// Полигон: земля, люди и выстрелы без остального боя.
namespace range {

using namespace callsign;

inline constexpr float kToEast = 0.0f;
inline constexpr float kToWest = 3.14159265f;

inline const Catalog& catalog() {
    static const Catalog all = make_data()->load_catalog(CALLSIGN_DATA_DIR);
    return all;
}

inline const ParameterTable& numbers() {
    static const ParameterTable all = make_data()->load_parameters(std::filesystem::path(CALLSIGN_DATA_DIR) / "ballistics" / "numbers.toml");
    return all;
}

inline WeaponId weapon(const std::string& name) {
    for (std::uint32_t i = 0; i < catalog().weapons.size(); ++i) {
        if (catalog().weapons[i].name == name) return {i};
    }
    throw std::invalid_argument("нет оружия " + name);
}

inline double number(const std::string& name, const char* what) { return catalog().weapons[weapon(name).value].numbers.at(what).value; }

// Каталог, где оружие бьёт точно в точку: видно саму модель, а не разброс.
inline Catalog exact() {
    Catalog all = catalog();
    for (WeaponType& each : all.weapons) each.numbers.set("spread_mrad", {});
    return all;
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

// Окоп с севера на юг: бруствер x 48,5-49, ров 49-50 глубиной 1,1 м. Боец стоит в (49,5; 50).
inline MapDesc trench_map() {
    MapDesc map = make_flat_map(100.0f, 100.0f);
    set_height(map, 48.5f, 40.0f, 49.0f, 60.0f, 0.55f);
    set_height(map, 49.0f, 40.0f, 50.0f, 60.0f, -1.1f);
    return map;
}

struct Stamped {
    Tick tick;
    Event event;
};

struct Range {
    explicit Range(const MapDesc& map = make_flat_map(100.0f, 100.0f), const Catalog& arms = exact(), std::uint64_t battle_seed = 1)
        : terrain(make_terrain(map)), ballistics(make_ballistics(*terrain, arms, numbers())), seed(battle_seed) {}

    FighterId add(Vec3 position, Stance stance = Stance::Standing, bool exposed = false, float facing = kToWest, Side side = Side::Ours) {
        Body body;
        body.id = {static_cast<std::uint32_t>(bodies.size())};
        body.side = side;
        body.pose = {position, facing, stance, exposed};
        bodies.push_back(body);
        return body.id;
    }

    void step(std::vector<Launch> launches = {}) {
        ++clock.tick;
        nearby.rebuild(bodies, 10.0f);
        BallisticsResult result = ballistics->advance({clock, {seed, clock.tick}, {bodies, nearby, {}}, projectiles, launches});
        projectiles = std::move(result.projectiles);
        for (Event& event : result.events) events.push_back({clock.tick, std::move(event)});
    }

    // Выстрел, и ждём, пока всё долетит.
    void fire(const Launch& launch) {
        step({launch});
        for (int i = 0; i < 2000 && !projectiles.flying.empty(); ++i) step();
        REQUIRE(projectiles.flying.empty());
    }

    template <class Kind>
    std::vector<std::pair<Tick, Kind>> all() const {
        std::vector<std::pair<Tick, Kind>> found;
        for (const Stamped& each : events) {
            if (const auto* body = std::get_if<Kind>(&each.event.body)) found.push_back({each.tick, *body});
        }
        return found;
    }

    std::vector<std::pair<Tick, Sound>> sounds(SoundKind kind) const {
        auto found = all<Sound>();
        std::erase_if(found, [&](const auto& each) { return each.second.kind != kind; });
        return found;
    }

    std::uint64_t digest() const {
        Digest d;
        for (const Stamped& each : events) d.all(each.tick, each.event);
        d.all(projectiles);
        return d.value();
    }

    std::unique_ptr<Terrain> terrain;
    std::unique_ptr<Ballistics> ballistics;
    std::uint64_t seed;
    std::vector<Body> bodies;
    SpatialIndex nearby;
    Clock clock;
    Projectiles projectiles;
    std::vector<Stamped> events;
};

}  // namespace range
