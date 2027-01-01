#pragma once

#include <span>
#include <string>

#include "fights.hpp"

namespace callsign::fights {

// Таблица Markdown «до и после» по боям, которые есть в обоих списках, с номерами до count.
std::string compare(std::span<const Fight> before, std::span<const Fight> after, std::uint64_t count);

// Вероятность, что доли a из n и b из n отличаются только от случая, точный критерий Фишера.
double chance(long a, long b, long n);

}  // namespace callsign::fights
