#pragma once

#include <memory>

#include "callsign/contracts/parts.hpp"

namespace callsign {

// Заглушка: боец помнит только то, что знал к началу боя.
std::unique_ptr<KnowledgePart> make_stub_knowledge();

}  // namespace callsign
