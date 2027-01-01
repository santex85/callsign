#pragma once

#include <span>
#include <string>

#include "fights.hpp"

namespace callsign::fights {

// Таблица Markdown «до и после» по боям, которые есть в обоих списках, с номерами до count.
std::string compare(std::span<const Fight> before, std::span<const Fight> after, std::uint64_t count);

// Бои, где случилось только в одной из версий. Вероятность такого или большего перекоса от одного случая, точный критерий Мак-Немара.
double chance(long only_before, long only_after);

}  // namespace callsign::fights
