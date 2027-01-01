#include "ground_map.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <numeric>

namespace callsign::navigation {
namespace {

constexpr double touch_m = 1e-4;  // касание препятствия не мешает
constexpr double ledge_m = 0.05;  // уступ уже этого не ступень: стенки до него и после него берут за один раз
constexpr int stand_side = 5;     // в клетке пять на пять мест, где можно встать
constexpr int middle_stand = stand_side * stand_side / 2;
constexpr std::uint8_t no_stand = 255;
constexpr double infinity = std::numeric_limits<double>::infinity();

// Места по порядку от середины клетки к краям.
const std::array<std::uint8_t, stand_side * stand_side> stand_order = [] {
    std::array<std::uint8_t, stand_side * stand_side> order{};
    std::iota(order.begin(), order.end(), std::uint8_t{0});
    std::stable_sort(order.begin(), order.end(), [](int a, int b) {
        const auto off = [](int i) {
            const int x = i % stand_side - stand_side / 2, y = i / stand_side - stand_side / 2;
            return x * x + y * y;
        };
        return off(a) < off(b);
    });
    return order;
}();

// Есть ли на куске [t0, t1] прямой точка внутри прямоугольника.
bool crosses(const double from[2], const double delta[2], double t0, double t1, const double low[2], const double high[2]) {
    for (int axis = 0; axis < 2; ++axis) {
        if (delta[axis] == 0.0) {
            if (from[axis] <= low[axis] || from[axis] >= high[axis]) return false;
            continue;
        }
        const double a = (low[axis] - from[axis]) / delta[axis], b = (high[axis] - from[axis]) / delta[axis];
        t0 = std::max(t0, std::min(a, b));
        t1 = std::min(t1, std::max(a, b));
    }
    return t0 <= t1;
}

}  // namespace

GroundMap::GroundMap(const MapDesc& map, const Terrain& terrain, const BodyShapes& body, double max_wall_m)
    : cell_m_(map.cell_m),
      columns_(map.tile_cells * map.tiles_x),
      rows_(map.tile_cells * map.tiles_y),
      radius_m_(body.at(Stance::Standing, false).half_width_m),
      tall_m_(body.at(Stance::Standing, false).top_m),
      bent_m_(body.at(Stance::Crouching, false).top_m),
      max_wall_m_(max_wall_m) {
    const auto count = static_cast<std::size_t>(columns_) * static_cast<std::size_t>(rows_);
    heights_.reserve(count);
    for (CellId cell = 0; cell < static_cast<CellId>(count); ++cell) heights_.push_back(terrain.height_at(center(cell)));
    find_boxes(map);
    find_stands();
    find_exits();
    find_components();
}

Vec2 GroundMap::center(CellId cell) const {
    return {static_cast<float>((cell % columns_ + 0.5) * cell_m_), static_cast<float>((cell / columns_ + 0.5) * cell_m_)};
}

bool GroundMap::can_stand(CellId cell) const { return stands_[static_cast<std::size_t>(cell)] != no_stand; }

bool GroundMap::tight(CellId cell) const { return stands_[static_cast<std::size_t>(cell)] != middle_stand; }

Vec2 GroundMap::spot(CellId cell, int place) const {
    const auto shifted = [&](CellId index, int step) {
        return static_cast<float>((index + (step + 0.5) / stand_side) * cell_m_);
    };
    return {shifted(cell % columns_, place % stand_side), shifted(cell / columns_, place / stand_side)};
}

Vec2 GroundMap::stand(CellId cell, Belief* belief) const {
    if (belief && tight(cell)) {
        for (const std::uint8_t place : stand_order) {
            const Vec2 p = spot(cell, place);
            if (climb_along(p, p, Start::Clear, belief)) return p;
        }
        return spot(cell, middle_stand);
    }
    return spot(cell, can_stand(cell) ? stands_[static_cast<std::size_t>(cell)] : middle_stand);
}

std::span<const std::uint32_t> GroundMap::boxes_near(CellId cell) const {
    const auto i = static_cast<std::size_t>(cell);
    return std::span(near_).subspan(near_start_[i], near_start_[i + 1] - near_start_[i]);
}

void GroundMap::find_boxes(const MapDesc& map) {
    for (const Obstacle& o : map.obstacles) {
        if (o.material != Material::Foliage) boxes_.push_back({o.min.x, o.min.y, o.max.x, o.max.y, o.min.z, o.max.z});
    }
    const auto for_each_cell = [&](const Box& box, auto&& visit) {
        for (CellId y = row(box.y0 - radius_m_); y <= row(box.y1 + radius_m_); ++y) {
            for (CellId x = column(box.x0 - radius_m_); x <= column(box.x1 + radius_m_); ++x) visit(static_cast<std::size_t>(id(x, y)));
        }
    };
    near_start_.assign(heights_.size() + 1, 0);
    for (const Box& box : boxes_) for_each_cell(box, [&](std::size_t cell) { ++near_start_[cell + 1]; });
    for (std::size_t i = 1; i < near_start_.size(); ++i) near_start_[i] += near_start_[i - 1];
    near_.resize(near_start_.back());
    std::vector<std::uint32_t> cursor(near_start_.begin(), near_start_.end() - 1);
    for (std::uint32_t b = 0; b < boxes_.size(); ++b) for_each_cell(boxes_[b], [&](std::size_t cell) { near_[cursor[cell]++] = b; });
}

void GroundMap::find_stands() {
    stands_.assign(heights_.size(), no_stand);
    for (CellId cell = 0; cell < static_cast<CellId>(heights_.size()); ++cell) {
        std::uint8_t& place = stands_[static_cast<std::size_t>(cell)];
        for (const std::uint8_t i : stand_order) {
            place = i;
            if (boxes_near(cell).empty()) break;
            if (climb_along(stand(cell), stand(cell))) break;
            place = no_stand;
        }
    }
}

void GroundMap::find_exits() {
    exits_.assign(heights_.size(), 0);
    easy_.assign(heights_.size(), 0);
    for (CellId y = 0; y < rows_; ++y) {
        for (CellId x = 0; x < columns_; ++x) {
            for (int d = 0; d < 4; ++d) {
                const CellId nx = x + steps[d].dx, ny = y + steps[d].dy;
                if (!has(nx, ny) || !can_stand(id(x, y)) || !can_stand(id(nx, ny))) continue;
                // Вдали от препятствий хватает высот, так карта готова в несколько раз быстрее.
                const bool open = boxes_near(id(x, y)).empty() && boxes_near(id(nx, ny)).empty();
                if (open ? !std::isfinite(step_climb(id(x, y), d)) : !climb_along(stand(id(x, y)), stand(id(nx, ny)))) continue;
                exits_[static_cast<std::size_t>(id(x, y))] |= static_cast<std::uint8_t>(1 << d);
                exits_[static_cast<std::size_t>(id(nx, ny))] |= static_cast<std::uint8_t>(1 << (d + 4));
                if (tight(id(x, y)) || tight(id(nx, ny))) continue;
                if (step_climb(id(x, y), d) == 0.0) easy_[static_cast<std::size_t>(id(x, y))] |= static_cast<std::uint8_t>(1 << d);
                if (step_climb(id(nx, ny), d + 4) == 0.0) easy_[static_cast<std::size_t>(id(nx, ny))] |= static_cast<std::uint8_t>(1 << (d + 4));
            }
        }
    }
}

void GroundMap::find_components() {
    components_.assign(heights_.size(), -1);
    std::int32_t next = 0;
    std::vector<CellId> open;
    for (CellId start = 0; start < static_cast<CellId>(heights_.size()); ++start) {
        if (component(start) >= 0 || !can_stand(start)) continue;
        components_[static_cast<std::size_t>(start)] = next;
        open.push_back(start);
        while (!open.empty()) {
            const CellId cell = open.back();
            open.pop_back();
            for (int d = 0; d < 8; ++d) {
                if (!can_step(cell, d)) continue;
                const CellId other = cell + steps[d].dy * columns_ + steps[d].dx;
                if (component(other) >= 0) continue;
                components_[static_cast<std::size_t>(other)] = next;
                open.push_back(other);
            }
        }
        ++next;
    }
}

std::optional<double> GroundMap::climb_between(CellId from, CellId to, Belief* belief) const {
    const double rise = double{height(to)} - height(from);
    if (rise != 0.0 && belief && !belief->knows_ground(rise > 0.0 ? to : from)) return 0.0;
    if (std::abs(rise) > max_wall_m_ + touch_m) return std::nullopt;
    return std::max(rise, 0.0);
}

// Ровно через угол. Тело задевает обе боковые клетки, поэтому обе должны быть по силам, как и весь перепад сразу:
// на самом углу ступить некуда. Подъём считаем по той, где легче.
std::optional<double> GroundMap::climb_over_corner(CellId from, int dx, int dy, Belief* belief) const {
    const CellId to = from + dy * columns_ + dx;
    if (!climb_between(from, to, belief)) return std::nullopt;
    std::optional<double> best;
    for (const CellId side : {from + dx, from + dy * columns_}) {
        const auto first = climb_between(from, side, belief), second = climb_between(side, to, belief);
        if (!first || !second) return std::nullopt;
        if (!best || *first + *second < *best) best = *first + *second;
    }
    return best;
}

double GroundMap::step_climb(CellId cell, int direction, Belief* belief) const {
    const Step step = steps[direction];
    if (step.dx != 0 && step.dy != 0) return climb_over_corner(cell, step.dx, step.dy, belief).value_or(infinity);
    return climb_between(cell, cell + step.dy * columns_ + step.dx, belief).value_or(infinity);
}

std::optional<double> GroundMap::climb_along(Vec2 a, Vec2 b, Start start, Belief* belief) const {
    const double from[2] = {a.x, a.y};
    const double delta[2] = {double{b.x} - a.x, double{b.y} - a.y};
    const double touch = touch_m / std::max(std::hypot(delta[0], delta[1]), touch_m);
    const auto blocked = [&](CellId cell, double t0, double t1) {
        for (const std::uint32_t i : boxes_near(cell)) {
            const Box& box = boxes_[i];
            const double floor = height(cell);
            if (box.z0 >= floor + tall_m_ - touch_m || box.z1 <= floor + touch_m) continue;
            const auto hits = [&](double margin, double begin, double end) {
                const double low[2] = {box.x0 - margin, box.y0 - margin}, high[2] = {box.x1 + margin, box.y1 + margin};
                return crosses(from, delta, begin, end, low, high);
            };
            const double wide = radius_m_ - touch_m;
            // У края низкого перекрытия голову пригибают, поэтому ширина тела тут не мешает.
            const bool overhead = box.z0 >= floor + bent_m_;
            double margin = overhead ? -touch_m : wide;
            if (!overhead && start != Start::Clear && hits(wide, 0.0, 0.0)) {
                const double gap = std::max({box.x0 - from[0], from[0] - box.x1, box.y0 - from[1], from[1] - box.y1});
                margin = start == Start::Away ? gap - touch_m : -touch_m;
            }
            if (hits(margin, t0, t1) && (!belief || belief->knows_box(i, cell))) return true;
        }
        return false;
    };

    CellId x = column(a.x), y = row(a.y);
    const int step_x = delta[0] > 0.0 ? 1 : -1, step_y = delta[1] > 0.0 ? 1 : -1;
    CellId left_x = std::abs(column(b.x) - x), left_y = std::abs(row(b.y) - y);
    const auto border = [&](int axis, CellId cell, int step) {
        return ((cell + (step > 0 ? 1 : 0)) * cell_m_ - from[axis]) / delta[axis];
    };
    const double ledge = ledge_m / std::max(std::hypot(delta[0], delta[1]), ledge_m);
    CellId before = no_cell;  // клетка, из которой только что вышли
    double climb = 0.0, t = 0.0;
    while (true) {
        const double next_x = left_x > 0 ? border(0, x, step_x) : infinity;
        const double next_y = left_y > 0 ? border(1, y, step_y) : infinity;
        const double next = std::min({next_x, next_y, 1.0});
        const CellId cell = id(x, y);
        if (blocked(cell, t, next)) return std::nullopt;
        if (left_x == 0 && left_y == 0) return climb;

        const bool corner = left_x > 0 && left_y > 0 && std::abs(next_x - next_y) <= touch;
        const bool along_x = corner || next_x < next_y;
        const bool along_y = corner || !along_x;
        const auto rise = corner ? climb_over_corner(cell, step_x, step_y, belief)
                                 : climb_between(cell, along_x ? cell + step_x : cell + step_y * columns_, belief);
        if (!rise) return std::nullopt;
        climb += *rise;
        const bool narrow = before != no_cell && next - t < ledge;
        if (along_x) x += step_x, --left_x;
        if (along_y) y += step_y, --left_y;
        if (narrow && !climb_between(before, id(x, y), belief)) return std::nullopt;
        before = cell;
        t = next;
    }
}

}  // namespace callsign::navigation
