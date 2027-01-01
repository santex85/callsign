#pragma once

#include <memory>

#include "callsign/contracts/parts.hpp"

namespace callsign {

// Заглушка: файлы не читает, возвращает пустые таблицы и ровную карту 100x100 м.
std::unique_ptr<DataLoader> make_stub_data();

}  // namespace callsign
