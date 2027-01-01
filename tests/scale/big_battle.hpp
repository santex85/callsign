#pragma once

#include <cstdint>
#include <filesystem>

#include "callsign/contracts/parts.hpp"

namespace callsign::scale {

enum class Ground : std::uint8_t {
    Open,    // ровное поле: все видят всех, самый тяжёлый случай для зрения
    Copies,  // карта прототипа, повторённая рядами: окопы, деревья и скаты настоящего вида
};

enum class Fire : std::uint8_t {
    Steady,  // все постреливают по очереди, пули идут рядом с целью
    Volley,  // раз в две секунды пуля пролетает рядом с каждым в один и тот же шаг: все сразу ищут укрытие
    None,    // стреляют, только если решили сами
};

// Проверочный бой для замера. Местом или сюжетом игры не является.
struct BigBattle {
    std::uint32_t per_side = 100;
    Ground ground = Ground::Open;
    bool night = false;
    Fire fire = Fire::Steady;
    std::uint32_t shots_per_minute = 30;  // на бойца, для Fire::Steady
    double seconds = 10.0;                // на сколько хватает расписания стрельбы
    std::uint64_t seed = 1;
};

// Плотность как у прототипа, 20 человек на гектар: карта растёт вместе с числом бойцов.
// Стороны стоят рядами на своих половинах, между ними полоса 40 м.
// Бойцы взяты из data/common/fighters.toml по кругу, одинаково для обеих сторон.
BattleSetup make_big_battle(const BigBattle& wanted, const Catalog& catalog, const std::filesystem::path& data_dir);

}  // namespace callsign::scale
