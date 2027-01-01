#pragma once

#include <cstddef>
#include <iosfwd>

#include "callsign/viewer/viewer.hpp"

namespace callsign::viewer {

// Продолжение боя для уже открытой страницы: всё, что случилось позже after, и причины начиная с номера texts_from.
// Строки идут разницей с последней строкой не позже after: она у страницы уже есть.
void write_film_part(const Film& film, Tick after, std::size_t texts_from, bool over, const StepTimes& times, std::ostream& out);

}  // namespace callsign::viewer
