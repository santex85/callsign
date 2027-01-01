#pragma once

#include <memory>

#include "callsign/contracts/parts.hpp"

namespace callsign {

// Заглушка: состояние не меняется, раны тоже.
std::unique_ptr<StatePart> make_stub_state();

}  // namespace callsign
