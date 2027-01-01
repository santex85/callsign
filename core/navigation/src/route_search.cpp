#include "route_search.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace callsign::navigation {
namespace {

constexpr std::size_t flood_after = 3000;  // клеток на отдельные поиски, дальше дешевле обходить всю округу
// Путь по клеткам длиннее прямого не больше чем в 1/0.92 раза.
constexpr double straight_share = 0.92;
constexpr double rounding_m = 1e-3;

double distance(Vec2 a, Vec2 b) {
    const double x = double{a.x} - b.x, y = double{a.y} - b.y;
    return std::sqrt(x * x + y * y);
}

// Самый короткий путь по клеткам без препятствий.
double grid_distance(Vec2 a, Vec2 b) {
    const double x = std::abs(double{a.x} - b.x), y = std::abs(double{a.y} - b.y);
    return std::max(x, y) + (std::numbers::sqrt2 - 1.0) * std::min(x, y);
}

}  // namespace

RouteSearch::Nodes::Nodes(const GroundMap& map)
    : columns_(map.columns()),
      page_columns_((map.columns() + side - 1) / side),
      page_of_(static_cast<std::size_t>(page_columns_ * ((map.rows() + side - 1) / side)), -1) {}

void RouteSearch::Nodes::clear() {
    std::fill(page_of_.begin(), page_of_.end(), -1);
    nodes_.clear();
}

RouteSearch::Node& RouteSearch::Nodes::at(CellId cell) {
    const CellId x = cell % columns_, y = cell / columns_;
    std::int32_t& page = page_of_[static_cast<std::size_t>(y / side * page_columns_ + x / side)];
    if (page < 0) {
        page = static_cast<std::int32_t>(nodes_.size());
        nodes_.resize(nodes_.size() + side * side);
    }
    return nodes_[static_cast<std::size_t>(page + y % side * side + x % side)];
}

RouteSearch::RouteSearch(const GroundMap& map, Vec2 from, double climb_cost, double max_length_m, Belief* belief)
    : map_(map), from_(from), climb_cost_(climb_cost), max_length_m_(max_length_m), belief_(belief), starts_(starts()), nodes_(map) {}

// Клетки рядом с точкой, до которых можно дойти по прямой.
std::vector<RouteSearch::Link> RouteSearch::links(Vec2 point, std::optional<GroundMap::Start> leaving) const {
    std::vector<Link> result;
    const CellId home = map_.cell_at(point);
    const CellId x = home % map_.columns(), y = home / map_.columns();
    for (CellId ny = y - 1; ny <= y + 1; ++ny) {
        for (CellId nx = x - 1; nx <= x + 1; ++nx) {
            if (!map_.has(nx, ny) || (!belief_ && map_.component(map_.id(nx, ny)) < 0)) continue;
            const Vec2 center = stand(map_.id(nx, ny));
            const auto climb = leaving ? map_.climb_along(point, center, *leaving, belief_)
                                       : map_.climb_along(center, point, GroundMap::Start::Clear, belief_);
            if (!climb) continue;
            const double length = distance(point, center);
            result.push_back({map_.id(nx, ny), length + climb_cost_ * *climb, length});
        }
    }
    return result;
}

std::vector<RouteSearch::Link> RouteSearch::starts() const {
    std::vector<Link> result = links(from_, GroundMap::Start::Away);
    return result.empty() ? links(from_, GroundMap::Start::Squeeze) : result;
}

bool RouteSearch::connected(CellId cell) const {
    if (belief_) return true;
    return std::any_of(starts_.begin(), starts_.end(),
                       [&](const Link& start) { return map_.component(start.cell) == map_.component(cell); });
}

std::vector<RouteSearch::Link> RouteSearch::ends(Vec2 goal) const {
    std::vector<Link> result = links(goal, std::nullopt);
    std::erase_if(result, [&](const Link& end) { return !connected(end.cell); });
    return result;
}

std::vector<CellId> RouteSearch::start_cells() const {
    std::vector<CellId> cells;
    for (const Link& start : starts_) cells.push_back(start.cell);
    return cells;
}

std::vector<CellId> RouteSearch::end_cells(Vec2 goal) const {
    std::vector<CellId> cells;
    for (const Link& end : ends(goal)) cells.push_back(end.cell);
    return cells;
}

// Дешевле прямой без лишних подъёмов пути не бывает, искать нечего.
std::optional<Route> RouteSearch::straight_to(Vec2 goal) const {
    const double rise = std::max(double{map_.height(goal)} - map_.height(from_), 0.0);
    const auto climb = map_.climb_along(from_, goal, GroundMap::Start::Away, belief_);
    if (!climb || *climb > rise + rounding_m) return std::nullopt;
    return Route{{goal}, distance(from_, goal)};
}

std::optional<Route> RouteSearch::to(Vec2 goal) {
    if (auto straight = straight_to(goal)) {
        if (straight->length_m > max_length_m_) return std::nullopt;
        return straight;
    }
    const std::vector<Link> ends = this->ends(goal);
    if (ends.empty()) return std::nullopt;

    if (!flooding_) {
        nodes_.clear();
        open_.clear();
    }
    const bool start_flood = !flooding_ && visited_ > flood_after;
    const bool fresh = !flooding_;
    flooding_ = flooding_ || start_flood;
    const auto end = explore(flooding_ ? nullptr : &goal, ends, fresh);
    if (!end) return std::nullopt;
    Route route = pull_straight(*end, goal);
    if (route.length_m > max_length_m_) return std::nullopt;
    return route;
}

std::optional<double> RouteSearch::length_to(Vec2 goal) {
    const double straight = distance(from_, goal);
    if (straight > max_length_m_) return std::nullopt;
    if (map_.climb_along(from_, goal, GroundMap::Start::Away, belief_)) return straight;
    const auto route = to(goal);
    if (!route) return std::nullopt;
    return route->length_m;
}

// Порядок полный: при равной оценке первым идёт тот, кто ближе к цели.
bool RouteSearch::Entry::operator<(const Entry& other) const {
    if (estimate != other.estimate) return estimate > other.estimate;
    if (cost != other.cost) return cost < other.cost;
    return cell > other.cell;
}

std::optional<RouteSearch::Link> RouteSearch::explore(const Vec2* goal, const std::vector<Link>& ends, bool fresh) {
    // Стоят не всегда в середине клетки, на это запас.
    const double slack = 1.5 * map_.cell_m();
    const float goal_height = goal ? map_.height(*goal) : 0.0f;
    const auto reach = [&](CellId cell, double cost, double length, CellId parent) {
        Node& node = nodes_.at(cell);
        if (node.closed || cost >= node.cost) return;
        double ahead = 0.0;
        if (goal) {
            const Vec2 here = map_.center(cell);
            if (length * straight_share + distance(here, *goal) > max_length_m_ + slack) return;
            ahead = std::max(grid_distance(here, *goal) - slack, 0.0) +
                    (belief_ ? 0.0 : climb_cost_ * std::max(double{goal_height} - map_.height(cell), 0.0));
        } else if (length * straight_share > max_length_m_ + slack) {
            return;
        }
        node = {cost, static_cast<float>(length), parent, false};
        open_.push_back({cost + ahead, cost, cell});
        std::push_heap(open_.begin(), open_.end());
    };
    if (fresh) {
        for (const Link& start : starts_) reach(start.cell, start.cost, start.length, no_cell);
    }
    std::optional<Link> best;
    double best_cost = anywhere;
    const auto arrive = [&](CellId cell, double cost) {
        for (const Link& end : ends) {
            if (end.cell == cell && cost + end.cost < best_cost) {
                best_cost = cost + end.cost;
                best = end;
            }
        }
    };
    if (!fresh) {
        for (const Link& end : ends) {
            if (const Node& node = nodes_.at(end.cell); node.closed) arrive(end.cell, node.cost);
        }
    }
    const double side = map_.cell_m(), diagonal = side * std::numbers::sqrt2;
    while (!open_.empty() && open_.front().estimate < best_cost) {
        std::pop_heap(open_.begin(), open_.end());
        const Entry top = open_.back();
        open_.pop_back();
        Node& node = nodes_.at(top.cell);
        if (node.closed) continue;
        node.closed = true;
        ++visited_;
        const double length = node.length;
        arrive(top.cell, top.cost);
        for (int d = 0; d < 8; ++d) {
            const GroundMap::Step step = GroundMap::steps[d];
            const CellId next = top.cell + step.dy * map_.columns() + step.dx;
            std::optional<double> climb = 0.0;
            const bool can = map_.can_step(top.cell, d);
            if (!can && !(belief_ && map_.has(top.cell % map_.columns() + step.dx, top.cell / map_.columns() + step.dy))) continue;
            // Пройти нельзя, но боец об этом может не знать. Где тесно, он может и встать иначе.
            if (!can || (belief_ && (map_.tight(top.cell) || map_.tight(next)))) {
                climb = map_.climb_along(stand(top.cell), stand(next), GroundMap::Start::Clear, belief_);
                if (!climb) continue;
            } else if (!map_.easy_step(top.cell, d)) {
                climb = map_.step_climb(top.cell, d, belief_);
            }
            if (map_.easy_step(top.cell, d)) {
                const double flat = step.dx != 0 && step.dy != 0 ? diagonal : side;
                reach(next, top.cost + flat, length + flat, top.cell);
            } else {
                const double flat = distance(stand(top.cell), stand(next));
                reach(next, top.cost + flat + climb_cost_ * *climb, length + flat, top.cell);
            }
        }
    }
    return best;
}

// Убирает лишние повороты. Спрямлять через подъём, который путь обошёл, нельзя.
Route RouteSearch::pull_straight(const Link& end, Vec2 goal) {
    std::vector<Vec2> line{goal};
    for (CellId cell = end.cell; cell != no_cell; cell = nodes_.at(cell).parent) line.push_back(stand(cell));
    line.push_back(from_);
    std::reverse(line.begin(), line.end());

    std::vector<double> climbed{0.0};
    for (std::size_t i = 1; i < line.size(); ++i) {
        climbed.push_back(climbed.back() + map_.climb_along(line[i - 1], line[i], i == 1 ? GroundMap::Start::Squeeze : GroundMap::Start::Clear, belief_).value_or(0.0));
    }
    Route route;
    for (std::size_t anchor = 0; anchor + 1 < line.size();) {
        const auto straight = [&](std::size_t next) {
            const auto climb = map_.climb_along(line[anchor], line[next], anchor == 0 ? GroundMap::Start::Away : GroundMap::Start::Clear, belief_);
            return climb && *climb <= climbed[next] - climbed[anchor] + rounding_m;
        };
        // Сначала шаг удваивается, потом половинится: каждый клочок пути проверяем несколько раз, а не сотни.
        std::size_t good = anchor + 1, jump = 1;
        while (good + jump < line.size() && straight(good + jump)) {
            good += jump;
            jump *= 2;
        }
        for (; jump > 0; jump /= 2) {
            if (good + jump < line.size() && straight(good + jump)) good += jump;
        }
        route.length_m += distance(line[anchor], line[good]);
        route.points.push_back(line[good]);
        anchor = good;
    }
    return route;
}

}  // namespace callsign::navigation
