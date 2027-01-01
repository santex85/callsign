#include "rough_map.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>

namespace callsign::navigation {
namespace {

constexpr CellId square_side = 16;        // клеток, это четыре метра
constexpr double same_level_m = 0.3;      // такой шаг ещё не подъём: пологий склон остаётся одним участком
constexpr float infinity = std::numeric_limits<float>::infinity();

double distance(Vec2 a, Vec2 b) { return std::hypot(double{a.x} - b.x, double{a.y} - b.y); }

// Из участка в участок ходят прямо и по диагонали, поэтому короче этого обычно не выходит.
float estimate(Vec2 a, Vec2 b) {
    const float x = std::abs(a.x - b.x), y = std::abs(a.y - b.y);
    return std::max(x, y) + (std::numbers::sqrt2_v<float> - 1.0f) * std::min(x, y);
}

}  // namespace

RoughMap::RoughMap(const GroundMap& map, double climb_cost) : map_(map) {
    find_areas();
    find_links(climb_cost);
}

void RoughMap::find_areas() {
    const CellId columns = map_.columns();
    area_of_.assign(static_cast<std::size_t>(columns) * static_cast<std::size_t>(map_.rows()), -1);
    std::vector<CellId> cells;
    for (CellId start = 0; start < static_cast<CellId>(area_of_.size()); ++start) {
        if (area_of_[static_cast<std::size_t>(start)] >= 0 || map_.component(start) < 0) continue;
        const auto area = static_cast<AreaId>(areas_.size());
        cells.assign(1, start);
        area_of_[static_cast<std::size_t>(start)] = area;
        double x = 0.0, y = 0.0, height = 0.0;
        for (std::size_t i = 0; i < cells.size(); ++i) {
            const CellId cell = cells[i], cx = cell % columns, cy = cell / columns;
            x += cx, y += cy, height += map_.height(cell);
            for (int d = 0; d < 8; ++d) {
                if (!map_.can_step(cell, d)) continue;
                const GroundMap::Step step = GroundMap::steps[d];
                const CellId next = map_.id(cx + step.dx, cy + step.dy);
                if ((cx + step.dx) / square_side != cx / square_side || (cy + step.dy) / square_side != cy / square_side) continue;
                if (area_of_[static_cast<std::size_t>(next)] >= 0) continue;
                const bool level = map_.easy_step(cell, d) && map_.easy_step(next, (d + 4) % 8);
                if (!level && std::max(map_.step_climb(cell, d), map_.step_climb(next, (d + 4) % 8)) > same_level_m) continue;
                area_of_[static_cast<std::size_t>(next)] = area;
                cells.push_back(next);
            }
        }
        const auto count = static_cast<double>(cells.size());
        const double center_x = x / count, center_y = y / count;
        const auto off = [&](CellId cell) {
            const double dx = cell % columns - center_x, dy = cell / columns - center_y;
            return dx * dx + dy * dy;
        };
        const CellId middle = *std::min_element(cells.begin(), cells.end(), [&](CellId a, CellId b) {
            return off(a) != off(b) ? off(a) < off(b) : a < b;
        });
        areas_.push_back({map_.stand(middle), static_cast<float>(height / count), 0});
    }
}

void RoughMap::find_links(double climb_cost) {
    struct Crossing {
        AreaId from, to;
        double climb;
    };
    std::vector<Crossing> crossings;
    for (CellId cell = 0; cell < static_cast<CellId>(area_of_.size()); ++cell) {
        for (int d = 0; d < 8; ++d) {
            if (!map_.can_step(cell, d)) continue;
            const GroundMap::Step step = GroundMap::steps[d];
            const AreaId from = area_of_[static_cast<std::size_t>(cell)];
            const AreaId to = area_of_[static_cast<std::size_t>(cell + step.dy * map_.columns() + step.dx)];
            if (from != to) crossings.push_back({from, to, map_.easy_step(cell, d) ? 0.0 : map_.step_climb(cell, d)});
        }
    }
    std::sort(crossings.begin(), crossings.end(), [](const Crossing& a, const Crossing& b) {
        return a.from != b.from ? a.from < b.from : a.to != b.to ? a.to < b.to : a.climb < b.climb;
    });
    // Из одинаковых остаётся первый, самый лёгкий.
    crossings.erase(std::unique(crossings.begin(), crossings.end(),
                                [](const Crossing& a, const Crossing& b) { return a.from == b.from && a.to == b.to; }),
                    crossings.end());
    std::size_t next = 0;
    for (std::size_t i = 0; i < areas_.size(); ++i) {
        areas_[i].first_link = static_cast<std::uint32_t>(links_.size());
        for (; next < crossings.size() && crossings[next].from == static_cast<AreaId>(i); ++next) {
            const Area& to = areas_[static_cast<std::size_t>(crossings[next].to)];
            const double length = distance(areas_[i].place, to.place);
            const double climb = std::max(crossings[next].climb, double{to.height} - areas_[i].height);
            links_.push_back({crossings[next].to, static_cast<float>(length), static_cast<float>(length + climb_cost * climb)});
        }
    }
}

std::span<const RoughMap::Link> RoughMap::links(AreaId area) const {
    const auto i = static_cast<std::size_t>(area);
    const std::size_t begin = areas_[i].first_link, end = i + 1 < areas_.size() ? areas_[i + 1].first_link : links_.size();
    return std::span(links_).subspan(begin, end - begin);
}

std::optional<Vec2> RoughMap::ahead(std::span<const CellId> starts, std::span<const CellId> ends, Vec2 goal, double ahead_m,
                                    double goal_gap_m) const {
    if (starts.empty() || ends.empty()) return std::nullopt;
    struct Node {
        float cost = infinity;
        float length = 0.0f;
        AreaId parent = -1;
        bool closed = false;
    };
    struct Entry {
        float estimate;
        AreaId area;
        bool operator<(const Entry& other) const { return estimate != other.estimate ? estimate > other.estimate : area > other.area; }
    };
    const auto area = [&](CellId cell) { return area_of_[static_cast<std::size_t>(cell)]; };
    std::vector<Node> nodes(areas_.size());
    std::vector<Entry> open;
    const Vec2 from = map_.center(starts.front());
    const auto reach = [&](AreaId to, float cost, float length, AreaId parent) {
        Node& node = nodes[static_cast<std::size_t>(to)];
        if (node.closed || cost >= node.cost) return;
        node = {cost, length, parent, false};
        open.push_back({cost + estimate(areas_[static_cast<std::size_t>(to)].place, goal), to});
        std::push_heap(open.begin(), open.end());
    };
    for (const CellId cell : starts) {
        const auto length = static_cast<float>(distance(from, areas_[static_cast<std::size_t>(area(cell))].place));
        reach(area(cell), length, length, -1);
    }
    AreaId last = -1;
    while (!open.empty() && last < 0) {
        std::pop_heap(open.begin(), open.end());
        const AreaId here = open.back().area;
        open.pop_back();
        Node& node = nodes[static_cast<std::size_t>(here)];
        if (node.closed) continue;
        node.closed = true;
        if (std::any_of(ends.begin(), ends.end(), [&](CellId cell) { return area(cell) == here; })) last = here;
        for (const Link& link : links(here)) reach(link.to, node.cost + link.cost, node.length + link.length, here);
    }
    std::optional<Vec2> found;
    for (AreaId at = last; at >= 0; at = nodes[static_cast<std::size_t>(at)].parent) {
        if (nodes[static_cast<std::size_t>(at)].length < ahead_m) break;
        const Vec2 place = areas_[static_cast<std::size_t>(at)].place;
        if (distance(place, goal) >= goal_gap_m) found = place;
    }
    return found;
}

}  // namespace callsign::navigation
