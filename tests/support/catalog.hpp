#pragma once

#include <cstdint>
#include <stdexcept>
#include <string>

#include "callsign/data/loader.hpp"

// Настоящий каталог из data/. Набору нужна часть callsign_data.
namespace support {

inline const callsign::Catalog& catalog() {
    static const callsign::Catalog all = callsign::make_data()->load_catalog(CALLSIGN_DATA_DIR);
    return all;
}

inline callsign::WeaponId weapon(const std::string& name) {
    for (std::uint32_t i = 0; i < catalog().weapons.size(); ++i) {
        if (catalog().weapons[i].name == name) return {i};
    }
    throw std::invalid_argument("нет оружия " + name);
}

}  // namespace support
