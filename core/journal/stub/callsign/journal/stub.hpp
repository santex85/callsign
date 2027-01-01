#pragma once

#include <memory>

#include "callsign/contracts/parts.hpp"

namespace callsign {

// Заглушка: ничего не записывает.
std::unique_ptr<Journal> make_stub_journal();

}  // namespace callsign
