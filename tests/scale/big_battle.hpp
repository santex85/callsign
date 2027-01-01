#pragma once

#include <cstdint>
#include <filesystem>

#include "callsign/contracts/parts.hpp"

namespace callsign::scale {

enum class Ground : std::uint8_t {
    Open,    // ровное поле: все видят всех, самый тяжёлый случай для зрения
    Copies,  // карта прототипа, повторённая рядами: окопы, деревья и скаты настоящего вида
};

// Проверочный бой для замера. Местом или сюжетом игры не является.
struct BigBattle {
    std::uint32_t per_side = 100;
    Ground ground = Ground::Open;
    bool night = false;
    // На бойца, по расписанию, в метре от места, где цель стояла в начале. 0: стреляют, только если решили сами.
    // Расписание не смотрит, в строю ли стрелок, поэтому с потерями его не сочетать.
    std::uint32_t shots_per_minute = 30;
    double seconds = 10.0;                // на сколько хватает расписания стрельбы
    std::uint64_t seed = 1;
};

// Плотность как у прототипа, 20 человек на гектар: карта растёт вместе с числом бойцов.
// Стороны стоят рядами на своих половинах, между ними полоса 40 м.
// К началу боя каждый знает своё отделение, восемь человек подряд, и стоят они рядом.
// Бойцы взяты из data/common/fighters.toml по кругу, одинаково для обеих сторон.
BattleSetup make_big_battle(const BigBattle& wanted, const Catalog& catalog, const std::filesystem::path& data_dir);

}  // namespace callsign::scale
