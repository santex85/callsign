#pragma once

#include <memory>

#include "callsign/contracts/parts.hpp"

namespace callsign {

// Заглушка: ровная земля на нуле, всё видно, препятствия не учитываются.
std::unique_ptr<Terrain> make_stub_terrain(const MapDesc& map);

}  // namespace callsign
