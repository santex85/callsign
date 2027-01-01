#pragma once

#include <memory>

#include "callsign/contracts/parts.hpp"

namespace callsign {

// Заглушка: дело начато и не кончается, боец стоит на месте.
std::unique_ptr<Actions> make_stub_actions();

}  // namespace callsign
