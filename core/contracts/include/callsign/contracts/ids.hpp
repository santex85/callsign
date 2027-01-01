#pragma once

#include <compare>
#include <cstdint>
#include <limits>

namespace callsign {

// Номер бойца равен его месту в списке бойцов боя.
struct FighterId {
    std::uint32_t value = std::numeric_limits<std::uint32_t>::max();
    auto operator<=>(const FighterId&) const = default;
};

// Номер строки в каталоге оружия (Catalog::weapons).
struct WeaponId {
    std::uint32_t value = std::numeric_limits<std::uint32_t>::max();
    auto operator<=>(const WeaponId&) const = default;
};

// Номер строки в каталоге угроз (Catalog::threats). Не перечисление: новая угроза это строка данных.
struct ThreatTypeId {
    std::uint32_t value = std::numeric_limits<std::uint32_t>::max();
    auto operator<=>(const ThreatTypeId&) const = default;
};

// Номер строки в каталоге осветительных мин (Catalog::flares).
struct FlareTypeId {
    std::uint32_t value = std::numeric_limits<std::uint32_t>::max();
    auto operator<=>(const FlareTypeId&) const = default;
};

enum class Side : std::uint8_t { Ours, Theirs };

}  // namespace callsign
