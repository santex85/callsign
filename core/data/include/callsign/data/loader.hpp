#pragma once

#include <memory>

#include "callsign/contracts/parts.hpp"

namespace callsign {

// Читает файлы TOML. Как их писать: data/common/README.md.
//
// load_parameters: один файл с числами части.
// load_catalog:    папка data/. Оружие и угрозы перечислены в common/weapons.toml и common/threats.toml,
//                  остальные части добавляют им числа в своих <часть>/weapons.toml и <часть>/threats.toml.
//                  Размеры тела лежат в common/body.toml, осветительные мины в common/flares.toml.
// load_fighters:   место, приказ, знания, страх и раны в файле не задаются, их ставит сценарий.
// load_map:        высота клетки относится к её центру.
std::unique_ptr<DataLoader> make_data();

}  // namespace callsign
