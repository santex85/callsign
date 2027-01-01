#pragma once

#include <memory>

#include "callsign/contracts/parts.hpp"

namespace callsign {

// Заглушка: боец всегда ждёт.
std::unique_ptr<DecisionPart> make_stub_decision();

}  // namespace callsign
