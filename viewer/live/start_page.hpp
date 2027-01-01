#pragma once

#include <string_view>

// viewer/live/start.html, вшитая в программу при сборке.
namespace callsign::live {

std::string_view start_html();

}  // namespace callsign::live
