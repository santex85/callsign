#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <tuple>
#include <vector>

#include "callsign/contracts/parts.hpp"
#include "awareness.hpp"
#include "ground_map.hpp"
#include "route_search.hpp"

namespace callsign::navigation {

struct CoverNumbers {
    double climb_cost = 0.0;
    float assumed_range_m = 0.0f;
    float shield_reach_m = 0.0f;
    float trench_sides = 0.0f;
    float spot_spacing_m = 0.0f;
    float edge_m = 0.0f;
};

// Ищет места, где можно спрятаться. Заранее отмечает места, рядом с которыми вообще есть преграда,
// а по запросу проверяет лучами только их.
class CoverFinder {
public:
    CoverFinder(const MapDesc& map, const Terrain& terrain, const GroundMap& ground, const BodyShapes& body,
                const CoverNumbers& numbers);

    std::vector<CoverSpot> find(const CoverQuery& query) const;

private:
    static constexpr int sides = 16;
    struct Place {
        CellId cell = no_cell;
        Vec2 center;  // где в клетке стоять
        std::int32_t middle = -1;  // если стоят не в середине: то же место в середине, номер в middles_
        bool roof = false;
        bool walls_near = false;            // рядом есть препятствие, одной земли для проверки мало
        float pit_m = 0.0f;                // на какой высоте над дном земля ещё закрывает почти со всех сторон
        std::array<float, sides> shield_m{};  // самая высокая преграда рядом в каждую сторону, считая от земли под ногами
    };
    // Угроза из запроса в удобном виде.
    struct Danger {
        bool by_parapet = false;
        bool by_trench = false;
        bool by_overhead = false;
        bool by_concealment = false;
        bool above = false;  // сверху: заслониться нельзя, только уйти вниз или под крышу
        bool can_answer = false;
        std::uint32_t index = 0;  // номер в запросе
        std::vector<Vec3> from;  // откуда может прилететь; первое место самое вероятное

        bool directed() const { return !above && (by_parapet || by_concealment); }
    };
    // Заслон засчитываем за всю группу угроз разом: обычно группа одна, а если просят и неполные места, у каждой угрозы своя.
    struct Dangers {
        std::vector<Danger> all;
        std::size_t group_size = 1;

        bool apart() const { return group_size < all.size(); }
        std::size_t groups() const { return all.size() / group_size; }
        std::span<const Danger> group(std::size_t i) const { return std::span(all).subspan(i * group_size, group_size); }
    };
    // Набор угроз по номерам в Dangers::all. Всё, что после 63-й, делит один знак: на ответ о самих угрозах это не влияет,
    // только на то, какие соседние места считать одинаковыми.
    using DangerSet = std::uint64_t;
    static constexpr DangerSet every_danger = ~DangerSet{0};
    static DangerSet only(std::size_t i) { return DangerSet{1} << std::min<std::size_t>(i, 63); }
    struct Shelter {
        Stance stance = Stance::Prone;
        bool parapet = false;
        bool trench = false;
        bool overhead = false;
        bool concealment = false;
        std::size_t saves = 0;  // от скольких угроз
        DangerSet saved = 0;    // и от каких
        std::vector<std::uint32_t> saves_from;  // те же угрозы номерами запроса
        bool can_return_fire = false;
    };
    // Чем больше, тем лучше: от скольких угроз спасает, можно ли ответить, насколько высокая поза.
    using Merit = std::tuple<std::size_t, bool, int>;
    // Какая преграда считается: рядом с местом или любая по дороге к врагу.
    enum class Shields { Ground, Near, Any };
    struct Found {
        CoverSpot spot;
        std::size_t saves = 0;
        Merit merit;
        DangerSet saved = 0;
    };

    Dangers read_threats(const CoverQuery& query, Awareness& aware) const;
    // Что вокруг места. Пусто: укрыться нечем. С aware считаем только известное.
    std::optional<Place> measure(CellId cell, Vec2 center, Awareness* aware = nullptr) const;
    float top(CellId cell, Awareness* aware) const { return aware ? aware->top(cell) : tops_[static_cast<std::size_t>(cell)]; }
    float ground_near(Vec2 p) const;
    float pit_at(Vec2 p) const;
    Vec3 on_ground(Vec2 p) const { return {p.x, p.y, ground_.height(p)}; }
    bool wide_shield(const Place& place, Vec3 source, Awareness* aware) const;
    bool wide_shield(const Place& place, std::span<const Danger> dangers, Awareness* aware) const;
    std::vector<std::uint8_t> cells_near_walls(const MapDesc& map) const;
    struct Promise {
        std::size_t saves = 0;   // от скольких угроз место может спасти
        DangerSet saved = 0;     // и от каких
        DangerSet shielded = 0;  // каким группам угроз рядом есть преграда
        float shield_m = 0.0f;   // выше этого роста рядом ничего не заслонит
    };
    enum class Width { Guess, Check };  // проверять ли, что преграда шире тела
    Promise promise(const Place& place, const Dangers& dangers, Width width, Awareness* aware = nullptr) const;
    float shield_from(const Place& place, std::span<const Danger> dangers) const;
    std::optional<Shelter> shelter_at(Vec3 p, float pit_m, bool roof, const Dangers& dangers, Shields shields, const Promise& promise,
                                      Awareness& aware) const;
    bool knows_shield(Vec3 p, const BodyShape& shape, std::span<const Danger> dangers, RayKind ray, Shields shields, Awareness& aware) const;
    template <class Closed>
    static bool every_point(Vec3 p, const BodyShape& shape, std::span<const Danger> dangers, Shields shields, Closed&& closed);
    bool hidden(Vec3 p, const BodyShape& shape, std::span<const Danger> dangers, RayKind ray, Shields shields) const;
    bool hits_near_ground(Vec3 point, Vec3 step, int steps, int& guess) const;
    float near_reach(float range_m) const { return std::min(numbers_.shield_reach_m, range_m - numbers_.shield_reach_m); }
    bool shielded_by_ground(Vec3 point, Vec3 source, int& guess) const;
    bool shielded(Vec3 point, Vec3 source, RayKind ray, Shields shields, int& guess) const;
    bool knows(Vec3 p, const CoverQuery& query, const Awareness& aware) const;
    bool can_return_fire(Vec3 p, Stance stance, std::span<const Danger> dangers, Awareness& aware) const;
    Stance highest_stance(const Place& place, const Promise& promise) const;
    bool may_return_fire(const Place& place, Stance highest, std::span<const Danger> dangers, Awareness& aware) const;
    static Merit merit(const Shelter& shelter);
    static CoverSpot describe(Vec3 p, const Shelter& shelter);

    class Search;  // один поиск, cover_search.cpp
    template <class Visit>
    void for_each_place(Vec2 center, double radius_m, Visit&& visit) const;

    const Terrain& terrain_;
    const GroundMap& ground_;
    BodyShapes body_;
    CoverNumbers numbers_;
    CellId stride_ = 1;       // места берём не в каждой клетке, а примерно через полметра
    CellId lattice_columns_ = 0;
    std::vector<std::int32_t> place_at_;  // номер места или -1
    std::vector<Place> places_;
    std::vector<Place> middles_;
    std::vector<Obstacle> obstacles_;
    std::vector<const Obstacle*> solids_;  // они же без листвы, порядок как у GroundMap
    ObstacleIndex index_;
    std::vector<std::uint8_t> near_walls_;
    std::vector<float> tops_;  // верх земли и всего, что останавливает пулю, в каждой клетке
};

}  // namespace callsign::navigation
