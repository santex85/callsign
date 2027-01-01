#pragma once

#include <string_view>

// Файлы из viewer/page, вшитые в программу при сборке.
namespace callsign::viewer {

std::string_view page_html();
std::string_view page_css();
std::string_view battle_js();
std::string_view view_js();

}  // namespace callsign::viewer
