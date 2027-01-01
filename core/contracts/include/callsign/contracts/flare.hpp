#pragma once

#include <span>
#include <vector>

#include "callsign/contracts/catalog.hpp"
#include "callsign/contracts/clock.hpp"
#include "callsign/contracts/ids.hpp"
#include "callsign/contracts/math.hpp"

namespace callsign {

// Осветительная мина по сценарию. Полёт до раскрытия не считаем: бойцу важен только свет.
struct ScriptedFlare {
    Tick tick = 1;  // шаг, на котором загорелась, не раньше первого
    FlareTypeId type;
    Vec3 position;  // где загорелась. Обычная высота лежит в каталоге: burst_height_m
};

// Горящий факел на парашюте. Светит от точки position, освещённость в люксах падает как intensity_cd / расстояние^2.
struct Flare {
    FlareTypeId type;
    Vec3 position;  // где он сейчас
    float intensity_cd = 0.0f;
    float age_s = 0.0f;  // ноль: загорелся только что
};

// Что горит после шага clock.tick. Зависит только от сценария и времени, поэтому просмотрщик
// получает то же самое для любого кадра записи. Ветер не учтён: факел опускается отвесно.
inline std::vector<Flare> burning_flares(std::span<const ScriptedFlare> scripted, std::span<const FlareType> types,
                                         const Clock& clock) {
    std::vector<Flare> burning;
    for (const ScriptedFlare& flare : scripted) {
        if (flare.tick > clock.tick) continue;
        const ParameterTable& numbers = types[flare.type.value].numbers;
        const double age = static_cast<double>(clock.tick - flare.tick) / clock.ticks_per_second;
        if (age >= numbers.at("burn_time_s").value) continue;
        const auto fallen = static_cast<float>(age * numbers.at("descent_mps").value);
        burning.push_back({flare.type, flare.position - Vec3{0.0f, 0.0f, fallen},
                           static_cast<float>(numbers.at("intensity_cd").value), static_cast<float>(age)});
    }
    return burning;
}

}  // namespace callsign
