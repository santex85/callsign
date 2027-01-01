#pragma once

#include <memory>

#include "callsign/contracts/parts.hpp"

namespace callsign {

// Заглушка: путь всегда прямая линия, укрытий нет.
std::unique_ptr<Navigation> make_stub_navigation();

}  // namespace callsign
