#include "big_battle.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <string>

#include "callsign/app/assemble.hpp"
#include "callsign/terrain/terrain.hpp"

namespace callsign::scale {
namespace {

constexpr float block_m = 100.0f;      // сторона карты прототипа
constexpr float people_per_block = 20.0f;
constexpr float no_mans_land_m = 40.0f;
constexpr float night_light = 0.05f;   // как ночью в сценарии 9

MapDesc repeat(const MapDesc& block, int across, int deep) {
    MapDesc map = block;
    map.tiles_x = block.tiles_x * across;
    map.tiles_y = block.tiles_y * deep;
    map.tiles.clear();
    map.obstacles.clear();
    for (int y = 0; y < map.tiles_y; ++y) {
        for (int x = 0; x < map.tiles_x; ++x) {
            MapTile tile = block.tiles[static_cast<std::size_t>(y % block.tiles_y * block.tiles_x + x % block.tiles_x)];
            tile.x = x;
            tile.y = y;
            map.tiles.push_back(std::move(tile));
        }
    }
    for (int y = 0; y < deep; ++y) {
        for (int x = 0; x < across; ++x) {
            const Vec3 shift{block.width_m() * static_cast<float>(x), block.depth_m() * static_cast<float>(y), 0.0f};
            for (Obstacle obstacle : block.obstacles) {
                obstacle.min = obstacle.min + shift;
                obstacle.max = obstacle.max + shift;
                map.obstacles.push_back(obstacle);
            }
        }
    }
    return map;
}

bool is_clear(const MapDesc& map, Vec2 p) {
    constexpr float margin_m = 0.5f;
    return p.x >= 0.0f && p.x < map.width_m() &&
           std::none_of(map.obstacles.begin(), map.obstacles.end(), [&](const Obstacle& o) {
               return p.x > o.min.x - margin_m && p.x < o.max.x + margin_m && p.y > o.min.y - margin_m && p.y < o.max.y + margin_m;
           });
}

// Ближайшее место левее или правее, где нет деревьев и перекрытий.
Vec2 clear_place(const MapDesc& map, Vec2 wanted) {
    for (float shift = 0.0f; shift < map.width_m(); shift += 0.25f) {
        for (const float x : {wanted.x + shift, wanted.x - shift}) {
            if (is_clear(map, {x, wanted.y})) return {x, wanted.y};
        }
    }
    throw std::runtime_error("на карте нет свободного места для бойца");
}

void add_side(BattleSetup& setup, const Terrain& land, const std::vector<FighterSpec>& people, Side side, std::uint32_t count) {
    const float width = setup.map.width_m();
    const float depth = setup.map.depth_m();
    const float half = (depth - no_mans_land_m) / 2.0f;
    const auto columns = static_cast<std::uint32_t>(std::ceil(std::sqrt(static_cast<float>(count) * width / half)));
    const std::uint32_t rows = (count + columns - 1) / columns;
    for (std::uint32_t i = 0; i < count; ++i) {
        FighterSpec fighter = people[i % people.size()];
        fighter.name = (side == Side::Ours ? "Свой " : "Чужой ") + std::to_string(i + 1);
        fighter.side = side;
        const float x = width * (static_cast<float>(i % columns) + 0.5f) / static_cast<float>(columns);
        const float y = half * (static_cast<float>(i / columns) + 0.5f) / static_cast<float>(rows);
        const Vec2 place = clear_place(setup.map, {x, side == Side::Ours ? y : depth - y});
        fighter.pose.position = {place.x, place.y, land.height_at(place)};
        fighter.pose.facing_rad = side == Side::Ours ? 1.57079633f : -1.57079633f;
        // Свои держат место, чужие идут на них. Пока решает заглушка, приказ ни на что не влияет.
        fighter.order.kind = side == Side::Ours ? OrderKind::Hold : OrderKind::Take;
        fighter.order.place = fighter.pose.position;
        if (side == Side::Theirs) {
            const Vec2 goal{place.x, half / 2.0f};
            fighter.order.place = {goal.x, goal.y, land.height_at(goal)};
        }
        fighter.order.radius_m = 15.0f;
        setup.fighters.push_back(std::move(fighter));
    }
}

constexpr double ticks_per_second = 20.0;

// Каждый по очереди стреляет в сторону противника, пуля идёт в метре от цели.
void add_steady_fire(BattleSetup& setup, const BigBattle& wanted) {
    if (wanted.shots_per_minute == 0) return;
    const double period = 60.0 * ticks_per_second / wanted.shots_per_minute;
    const std::uint32_t side = wanted.per_side;
    for (std::uint32_t i = 0; i < 2 * side; ++i) {
        const FighterSpec& shooter = setup.fighters[i];
        for (std::uint32_t shot = 0;; ++shot) {
            // Сдвиг на номер: иначе все выстрелили бы в один шаг.
            const auto tick = static_cast<Tick>(1.0 + period * (shot + static_cast<double>(i * 7 % 20) / 20.0));
            if (static_cast<double>(tick) > wanted.seconds * ticks_per_second) break;
            const std::uint32_t target = (i % side + shot * 13) % side + (i < side ? side : 0);
            Launch launch;
            launch.shooter = FighterId{i};
            launch.weapon = shooter.loadout.weapon;
            launch.muzzle = shooter.pose.position + Vec3{0.0f, 0.0f, 1.4f};
            launch.aim_point = setup.fighters[target].pose.position + Vec3{1.0f, 0.0f, 1.4f};
            setup.scripted_launches.push_back({tick, launch});
        }
    }
}

// Пуля ниоткуда рядом с каждым в один шаг, затем тишина. Летит сверху наискось, чтобы достать и до окопа.
void add_volleys(BattleSetup& setup, const BigBattle& wanted) {
    const WeaponId weapon = setup.fighters.front().loadout.weapon;
    for (double at_s = 2.0; at_s < wanted.seconds; at_s += 2.0) {
        for (const FighterSpec& target : setup.fighters) {
            const float front = target.side == Side::Ours ? 1.0f : -1.0f;
            const Vec3 beside = target.pose.position + Vec3{1.0f, 0.0f, 1.0f};
            setup.scripted_launches.push_back(
                {static_cast<Tick>(at_s * ticks_per_second), {std::nullopt, weapon, beside + Vec3{0.0f, 3.0f * front, 4.0f}, beside}});
        }
    }
}

}  // namespace

BattleSetup make_big_battle(const BigBattle& wanted, const Catalog& catalog, const std::filesystem::path& data_dir) {
    if (wanted.per_side == 0) throw std::invalid_argument("в бою должен быть хотя бы один боец на сторону");
    const auto loader = make_data_loader();
    const std::vector<FighterSpec> people = loader->load_fighters(data_dir / "common/fighters.toml", catalog);
    if (people.empty()) throw std::invalid_argument("в fighters.toml нет бойцов");

    // Фронт вдвое длиннее глубины, но в глубину не меньше двух кусков: по одному на сторону.
    const float blocks = std::ceil(2.0f * static_cast<float>(wanted.per_side) / people_per_block);
    const int deep = std::max(2, static_cast<int>(std::lround(std::sqrt(blocks / 2.0f))));
    const int across = static_cast<int>(std::ceil(blocks / static_cast<float>(deep)));

    BattleSetup setup;
    setup.seed = wanted.seed;
    setup.environment.light = wanted.night ? night_light : 1.0f;
    setup.map = wanted.ground == Ground::Open
                    ? make_flat_map(block_m * static_cast<float>(across), block_m * static_cast<float>(deep))
                    : repeat(loader->load_map(data_dir / "maps/prototype.toml"), across, deep);
    const auto land = make_terrain(setup.map);
    add_side(setup, *land, people, Side::Ours, wanted.per_side);
    add_side(setup, *land, people, Side::Theirs, wanted.per_side);
    if (wanted.fire == Fire::Steady) add_steady_fire(setup, wanted);
    if (wanted.fire == Fire::Volley) add_volleys(setup, wanted);
    return setup;
}

}  // namespace callsign::scale
