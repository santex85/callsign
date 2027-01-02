#pragma once

#include <string_view>

#include "callsign/contracts/parts.hpp"

// Общие типы словами для игрока. Новое значение без слова не даст собрать код.
namespace callsign::viewer {

std::string_view word(ActionKind v);
std::string_view word(ActionPhase v);
std::string_view word(Argument v);
std::string_view word(Stance v);
std::string_view word(Condition v);
std::string_view word(FearStage v);
std::string_view word(OrderKind v);
std::string_view word(OrderReason v);
std::string_view word(Motive v);
std::string_view word(MomentKind v);
std::string_view word(RiskLimit v);
std::string_view word(BodyRegion v);
std::string_view word(Material v);
std::string_view word(Protection v);
std::string_view word(CanRespond v);

}  // namespace callsign::viewer
