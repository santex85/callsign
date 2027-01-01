#pragma once

#include <memory>

#include "callsign/contracts/parts.hpp"

namespace callsign {

// Заглушка: командир молчит.
std::unique_ptr<SquadPart> make_stub_squad();

}  // namespace callsign
