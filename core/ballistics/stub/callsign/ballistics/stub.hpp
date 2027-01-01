#pragma once

#include <memory>

#include "callsign/contracts/parts.hpp"

namespace callsign {

// Заглушка: выстрелы пропадают, никто ни в кого не попадает.
std::unique_ptr<Ballistics> make_stub_ballistics();

}  // namespace callsign
