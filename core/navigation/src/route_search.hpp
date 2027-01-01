#pragma once

#include <cstdint>
#include <limits>
#include <optional>
#include <vector>

#include "ground_map.hpp"

namespace callsign::navigation {

struct Route {
    std::vector<Vec2> points;  // без начальной
    double length_m = 0.0;
};

// Пути из одной точки. Первые цели ищет по одной, а когда это становится дорого, обходит округу кругами
// и больше ничего не считает дважды.
class RouteSearch {
public:
    static constexpr double anywhere = std::numeric_limits<double>::infinity();

    // Дальше max_length_m пути не ищет.
    // belief: путь ищем таким, каким его представляет боец. О незнакомой преграде он не знает и идёт сквозь неё.
    RouteSearch(const GroundMap& map, Vec2 from, double climb_cost, double max_length_m = anywhere, Belief* belief = nullptr);

    // Самый дешёвый путь: подъёмы обходит, если обход недалёкий.
    std::optional<Route> to(Vec2 goal);
    // Сколько метров идти. Если по прямой вообще можно пройти, пусть и с подъёмом, это прямая: так намного быстрее.
    std::optional<double> length_to(Vec2 goal);
    // Связана ли клетка с началом хоть каким-то путём. С belief заранее не узнать, тогда всегда да.
    bool connected(CellId cell) const;

    // Прямая, если лучше неё пути быть не может.
    std::optional<Route> straight_to(Vec2 goal) const;
    // Клетки, с которых путь начинается, и клетки, через которые приходят к цели. Пусто: пути нет.
    std::vector<CellId> start_cells() const;
    std::vector<CellId> end_cells(Vec2 goal) const;

private:
    struct Link {
        CellId cell = no_cell;
        double cost = 0.0;
        double length = 0.0;
    };
    struct Node {
        double cost = std::numeric_limits<double>::infinity();
        float length = 0.0f;
        CellId parent = no_cell;
        bool closed = false;
    };
    // Память растёт с пройденной землёй, а не с размером карты.
    class Nodes {
    public:
        explicit Nodes(const GroundMap& map);
        void clear();
        Node& at(CellId cell);

    private:
        static constexpr CellId side = 16;
        CellId columns_;
        CellId page_columns_;
        std::vector<std::int32_t> page_of_;
        std::vector<Node> nodes_;
    };

    // leaving пуст: идут к точке, а не от неё.
    std::vector<Link> links(Vec2 point, std::optional<GroundMap::Start> leaving) const;
    std::vector<Link> starts() const;
    Vec2 stand(CellId cell) const { return belief_ ? belief_->stand(cell) : map_.stand(cell); }
    std::vector<Link> ends(Vec2 goal) const;
    struct Entry {
        double estimate;
        double cost;
        CellId cell;
        bool operator<(const Entry& other) const;
    };
    // Обходит клетки от начала, пока не дойдёт до цели. Без goal: во все стороны поровну, и обход можно продолжить (fresh = false).
    std::optional<Link> explore(const Vec2* goal, const std::vector<Link>& ends, bool fresh);
    Route pull_straight(const Link& end, Vec2 goal);

    const GroundMap& map_;
    Vec2 from_;
    double climb_cost_;
    double max_length_m_;
    Belief* belief_;
    std::vector<Link> starts_;
    Nodes nodes_;
    std::vector<Entry> open_;
    std::size_t visited_ = 0;
    bool flooding_ = false;
};

}  // namespace callsign::navigation
