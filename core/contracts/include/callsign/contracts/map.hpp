#pragma once

#include <cmath>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <vector>

#include "callsign/contracts/ids.hpp"
#include "callsign/contracts/math.hpp"

namespace callsign {

// Земля хранится участками: большая карта это просто больше участков.
struct MapTile {
    int x = 0;  // номер участка, не метры
    int y = 0;
    std::vector<float> heights;  // tile_cells * tile_cells высот в метрах, построчно по Y
    // Высота относится к центру клетки и действует на всю клетку: это столбик с плоским верхом.
};

enum class Material : std::uint8_t { Soil, Wood, Brick, Concrete, Metal, Foliage };

// Препятствие: коробка вдоль осей. Перекрытие окопа это тоже препятствие.
// Окопы и брустверы задаются высотами.
struct Obstacle {
    Vec3 min;
    Vec3 max;
    Material material = Material::Soil;
};

// Граната на проволоке поперёк пути. Кто поставил, тот о ней знает.
struct Tripwire {
    Vec3 from;  // здесь привязана граната
    Vec3 to;
    Side side = Side::Ours;

    friend bool operator==(const Tripwire&, const Tripwire&) = default;
};

struct MapDesc {
    float cell_m = 0.25f;
    int tile_cells = 100;  // сторона участка в клетках, при клетке 25 см это 25 м
    int tiles_x = 0;
    int tiles_y = 0;
    std::vector<MapTile> tiles;  // tiles_x * tiles_y штук, построчно по Y
    std::vector<Obstacle> obstacles;
    std::vector<Tripwire> tripwires = {};
    std::string tripwire_charge = {};  // какая граната на них стоит, название из каталога

    float tile_m() const { return cell_m * static_cast<float>(tile_cells); }
    float width_m() const { return tile_m() * static_cast<float>(tiles_x); }
    float depth_m() const { return tile_m() * static_cast<float>(tiles_y); }
};

// Ровная карта. Размер округляется вверх до целых участков.
inline MapDesc make_flat_map(float width_m, float depth_m) {
    if (!(width_m > 0.0f) || !(depth_m > 0.0f)) throw std::invalid_argument("размер карты должен быть больше нуля");
    MapDesc map;
    map.tiles_x = static_cast<int>(std::ceil(width_m / map.tile_m()));
    map.tiles_y = static_cast<int>(std::ceil(depth_m / map.tile_m()));
    const auto cells = static_cast<std::size_t>(map.tile_cells) * static_cast<std::size_t>(map.tile_cells);
    for (int y = 0; y < map.tiles_y; ++y) {
        for (int x = 0; x < map.tiles_x; ++x) map.tiles.push_back({x, y, std::vector<float>(cells, 0.0f)});
    }
    return map;
}

}  // namespace callsign
