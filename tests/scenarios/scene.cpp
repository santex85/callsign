#include "scene.hpp"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <stdexcept>

#include "callsign/data/loader.hpp"

namespace scenarios {
namespace {

const FighterSpec& profile(const std::string& name) {
    static const std::vector<FighterSpec> all =
        make_data()->load_fighters(std::filesystem::path(CALLSIGN_DATA_DIR) / "common" / "fighters.toml", game_catalog());
    const auto found = std::find_if(all.begin(), all.end(), [&](const FighterSpec& f) { return f.name == name; });
    if (found == all.end()) throw std::invalid_argument("нет такого бойца: " + name);
    return *found;
}

void set_height(MapDesc& map, float x0, float y0, float x1, float y1, float height) {
    for (MapTile& tile : map.tiles) {
        for (int row = 0; row < map.tile_cells; ++row) {
            for (int column = 0; column < map.tile_cells; ++column) {
                const float x = (static_cast<float>(tile.x * map.tile_cells + column) + 0.5f) * map.cell_m;
                const float y = (static_cast<float>(tile.y * map.tile_cells + row) + 0.5f) * map.cell_m;
                if (x < x0 || x > x1 || y < y0 || y > y1) continue;
                tile.heights[static_cast<std::size_t>(row * map.tile_cells + column)] = height;
            }
        }
    }
}

}  // namespace

bool Trench::contains(Vec3 p, float margin_m) const {
    return p.x >= x0 - margin_m && p.x <= x1 + margin_m && p.y >= y0 - margin_m && p.y <= y1 + margin_m;
}

const Catalog& game_catalog() {
    static const Catalog catalog = make_data()->load_catalog(CALLSIGN_DATA_DIR);
    return catalog;
}

Arsenal find_arsenal(const Catalog& catalog) {
    Arsenal arsenal;
    const auto find = [&](const char* name) {
        for (std::uint32_t i = 0; i < catalog.weapons.size(); ++i) {
            if (catalog.weapons[i].name == name) return WeaponId{i};
        }
        arsenal.missing += std::string(arsenal.missing.empty() ? "" : ", ") + name;
        return WeaponId{};
    };
    arsenal.rifle = find("АК-74");
    arsenal.rgd5 = find("РГД-5");
    arsenal.f1 = find("Ф-1");
    arsenal.mortar = find("82-мм миномёт");
    if (!catalog.flares.empty()) {
        arsenal.flare = FlareTypeId{0};
        arsenal.flare_height_m = static_cast<float>(catalog.flares.front().numbers.at("burst_height_m").value);
    }
    return arsenal;
}

// Соединённые окопы копать после их брустверов: выемка срезает чужой бруствер.
void Scene::dig(const Trench& t, bool front_parapet) {
    if (front_parapet) set_height(setup.map, t.x0, t.y1, t.x1, t.y1 + 0.5f, t.lip);
    trenches.push_back(t);
    for (const Trench& each : trenches) set_height(setup.map, each.x0, each.y0, each.x1, each.y1, each.floor);
}

void Scene::add_puppet(Puppet puppet) {
    FighterSpec spec;
    spec.name = "манекен " + std::to_string(puppets.size() + 1);
    spec.side = Side::Theirs;
    spec.pose = puppet.pose(0.0);
    spec.loadout.weapon = arsenal.rifle;
    spec.loadout.rounds_loaded = 30;
    setup.fighters.push_back(spec);
    puppets.push_back(std::move(puppet));
}

void Scene::knows(const Trench& t) {
    // Круги вдоль окопа, а не один большой: лишней земли боец не знает.
    const bool along_x = t.x1 - t.x0 >= t.y1 - t.y0;
    const float from = along_x ? t.x0 : t.y0, to = along_x ? t.x1 : t.y1;
    for (float at = from + 0.5f; at < to; at += 1.0f) {
        const Vec3 center = along_x ? Vec3{at, t.middle().y, t.floor} : Vec3{t.middle().x, at, t.floor};
        subject().knowledge.familiar.push_back({center, 1.2f});
    }
}

const Trench* Scene::trench_at(Vec3 p) const {
    const auto found = std::find_if(trenches.begin(), trenches.end(), [&](const Trench& t) { return t.contains(p); });
    return found == trenches.end() ? nullptr : &*found;
}

bool Scene::covered(const Pose& pose) const {
    const Trench* trench = trench_at(pose.position);
    return trench && top_position(pose).z <= trench->lip + 0.05f;
}

Scene make_scene(const std::string& fighter, const Arsenal& arsenal, std::uint64_t seed) {
    Scene scene;
    scene.arsenal = arsenal;
    scene.setup.seed = seed;
    scene.setup.map = make_flat_map(100.0f, 100.0f);
    // Человек берётся из данных игры, обстановку и запас ставит сценарий.
    FighterSpec spec = profile(fighter);
    spec.side = Side::Ours;
    // Автомат у всех, и у пулемётчика тоже: сравниваем людей, а не оружие.
    spec.loadout = {arsenal.rifle, 30, 120, arsenal.rgd5, 0, 2};
    scene.setup.fighters.push_back(spec);
    return scene;
}

const std::vector<std::string>& fighter_names() {
    static const std::vector<std::string> names{"Мастер", "Сыч", "Кремень", "Спичка", "Лис", "Док", "Якорь", "Малёк"};
    return names;
}

bool is_experienced(const std::string& fighter) { return profile(fighter).state.experience >= 1.0f; }

bool clear_line(const MapDesc& map, Vec3 from, Vec3 to, bool sight) {
    const int steps = static_cast<int>(length(to - from) / 0.01f);
    for (int i = 1; i < steps; ++i) {
        const Vec3 p = from + (to - from) * (static_cast<float>(i) / static_cast<float>(steps));
        // За краем карты земли нет, и закрывать взгляд там нечему: сорвавшийся боец может туда убежать.
        if (p.x >= 0.0f && p.y >= 0.0f && p.x < map.width_m() && p.y < map.depth_m()) {
            const int column = static_cast<int>(p.x / map.cell_m), row = static_cast<int>(p.y / map.cell_m);
            const MapTile& tile = map.tiles.at(static_cast<std::size_t>(row / map.tile_cells * map.tiles_x + column / map.tile_cells));
            const int cell = row % map.tile_cells * map.tile_cells + column % map.tile_cells;
            if (p.z < tile.heights[static_cast<std::size_t>(cell)]) return false;
        }
        for (const Obstacle& o : map.obstacles) {
            if (!sight && o.material == Material::Foliage) continue;
            if (p.x >= o.min.x && p.x <= o.max.x && p.y >= o.min.y && p.y <= o.max.y && p.z >= o.min.z && p.z <= o.max.z) return false;
        }
    }
    return true;
}

Pose pose_at(Vec3 position, Stance stance, bool exposed, float facing_rad) {
    return {position, facing_rad, stance, exposed};
}

Vec3 Scene::aim_over(const Pose& pose) const {
    Vec3 aim = top_position(pose) + Vec3{0.0f, 0.0f, kOverhead};
    if (const Trench* trench = trench_at(pose.position)) aim.z = std::max(aim.z, trench->lip + 0.15f);
    return aim;
}

std::function<bool(Tick)> bursts(double from_s, double to_s, double period_s, double shift_s) {
    const auto ticks = [](double s) { return static_cast<Tick>(std::llround(s * kTicksPerSecond)); };
    return [=](Tick tick) {
        const Tick since = tick - ticks(from_s + shift_s);
        if (since < 0 || tick >= ticks(to_s)) return false;
        const Tick phase = since % ticks(period_s);
        return phase == 0 || phase == 2 || phase == 4;
    };
}

}  // namespace scenarios
