#pragma once

#include <cstdint>

#include "callsign/contracts/parts.hpp"

namespace callsign {

// Собирает ядро. Здесь решается, какая часть настоящая, а какая пока заглушка.
Parts assemble_parts(const MapDesc& map);

// Пустой бой: ровная карта 100x100 м, бойцы стоят двумя группами у противоположных краёв.
BattleSetup make_empty_battle(std::uint32_t ours, std::uint32_t theirs, std::uint64_t seed);

}  // namespace callsign
