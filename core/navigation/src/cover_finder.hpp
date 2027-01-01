#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <optional>
#include <tuple>
#include <vector>

#include "callsign/contracts/parts.hpp"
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
        std::vector<Vec3> from;  // откуда может прилететь; первое место самое вероятное

        bool directed() const { return !above && (by_parapet || by_concealment); }
    };
    struct Shelter {
        Stance stance = Stance::Prone;
        bool parapet = false;
        bool trench = false;
        bool overhead = false;
        bool concealment = false;
        std::size_t saves = 0;  // от скольких угроз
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
    };

    std::vector<Danger> read_threats(const CoverQuery& query) const;
    float pit_at(Vec2 p) const;
    Vec3 on_ground(Vec2 p) const { return {p.x, p.y, ground_.height(p)}; }
    bool wide_shield(const Place& place, Vec3 source) const;
    bool wide_shield(const Place& place, const std::vector<Danger>& dangers) const;
    std::vector<std::uint8_t> cells_near_walls(const MapDesc& map) const;
    struct Promise {
        std::size_t saves = 0;   // от скольких угроз место может спасти
        std::size_t saves_unshielded = 0;  // то же, если преграда со стороны врага окажется слишком узкой
        float shield_m = 0.0f;  // выше этого роста рядом ничего не заслонит
    };
    Promise promise(const Place& place, const std::vector<Danger>& dangers) const;
    // Какие преграды боец видит, а какие нет. Помним до конца одного запроса, чтобы не смотреть дважды.
    struct Awareness {
        struct Shield {
            CellId cell = no_cell;
            const Obstacle* obstacle = nullptr;  // пусто: земля
            bool seen = false;
        };
        const CoverQuery& query;
        std::vector<Shield> shields;
    };
    std::optional<Shelter> shelter_at(Vec3 p, float pit_m, bool roof, const std::vector<Danger>& dangers, Shields shields, float shield_m,
                                      Awareness& aware) const;
    bool knows_shield(Vec3 p, const BodyShape& shape, const std::vector<Danger>& dangers, RayKind ray, Shields shields, Awareness& aware) const;
    bool sees_shield(Vec3 at, const Obstacle* obstacle, Vec3 eye) const;
    bool knows_roof(Vec3 p, const CoverQuery& query) const;
    static bool familiar(Vec2 p, const CoverQuery& query);
    bool hidden(Vec3 p, const BodyShape& shape, const std::vector<Danger>& dangers, RayKind ray, Shields shields) const;
    bool hits_near_ground(Vec3 point, Vec3 step, int steps, int& guess) const;
    float near_reach(float range_m) const { return std::min(numbers_.shield_reach_m, range_m - numbers_.shield_reach_m); }
    bool shielded_by_ground(Vec3 point, Vec3 source, int& guess) const;
    bool shielded(Vec3 point, Vec3 source, RayKind ray, Shields shields, int& guess) const;
    bool knows(Vec3 p, const CoverQuery& query) const;
    bool can_return_fire(Vec3 p, Stance stance, const std::vector<Danger>& dangers) const;
    Stance highest_stance(const Place& place, const Promise& promise) const;
    bool may_return_fire(const Place& place, Stance highest, const std::vector<Danger>& dangers) const;
    static Merit merit(const Shelter& shelter);
    static CoverSpot describe(Vec3 p, const Shelter& shelter);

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
    std::vector<Obstacle> obstacles_;
    std::vector<float> tops_;  // верх земли и всего, что останавливает пулю, в каждой клетке
};

}  // namespace callsign::navigation
