#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

#include "ground_map.hpp"

namespace callsign::navigation {

// Грубая карта для дальних путей. Земля поделена на квадраты, квадрат на участки: внутри участка ходят без подъёмов.
// Участки связаны, где между ними есть шаг. Поэтому найденный здесь путь всегда существует и на точной карте.
class RoughMap {
public:
    RoughMap(const GroundMap& map, double climb_cost);

    // Место на грубом пути, где от начала пройдено ahead_m, а до цели по прямой ещё не меньше goal_gap_m. Там можно стоять.
    // Пусто: весь путь короче, или такого места на нём нет, или пути нет.
    // starts и ends: клетки, с которых выходят и через которые приходят к goal.
    std::optional<Vec2> ahead(std::span<const CellId> starts, std::span<const CellId> ends, Vec2 goal, double ahead_m,
                              double goal_gap_m) const;

private:
    using AreaId = std::int32_t;
    struct Area {
        Vec2 place;           // где стоят в клетке, ближайшей к середине участка
        float height = 0.0f;  // средняя
        std::uint32_t first_link = 0;
    };
    struct Link {
        AreaId to;
        float length;
        float cost;
    };

    void find_areas();
    void find_links(double climb_cost);
    std::span<const Link> links(AreaId area) const;

    const GroundMap& map_;
    std::vector<AreaId> area_of_;  // для каждой клетки, -1: стоять нельзя
    std::vector<Area> areas_;
    std::vector<Link> links_;
};

}  // namespace callsign::navigation
