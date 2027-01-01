#pragma once

#include <cstddef>

#include "callsign/contracts/map.hpp"

namespace support {

// Высота клеток, середина которых строго внутри прямоугольника.
inline void set_height(callsign::MapDesc& map, float x0, float y0, float x1, float y1, float height) {
    for (callsign::MapTile& tile : map.tiles) {
        for (int i = 0; i < map.tile_cells * map.tile_cells; ++i) {
            const float x = (static_cast<float>(tile.x * map.tile_cells + i % map.tile_cells) + 0.5f) * map.cell_m;
            const float y = (static_cast<float>(tile.y * map.tile_cells + i / map.tile_cells) + 0.5f) * map.cell_m;
            if (x > x0 && x < x1 && y > y0 && y < y1) tile.heights[static_cast<std::size_t>(i)] = height;
        }
    }
}

}  // namespace support
