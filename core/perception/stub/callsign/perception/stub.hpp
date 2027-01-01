#pragma once

#include <memory>

#include "callsign/contracts/parts.hpp"

namespace callsign {

// Заглушка: боец ничего не видит и не слышит.
std::unique_ptr<Perception> make_stub_perception();

}  // namespace callsign
