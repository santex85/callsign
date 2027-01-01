#include "callsign/terrain/terrain.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <vector>

namespace callsign {
namespace {

constexpr int block_cells = 10;          // блок 10x10 клеток проверяется разом: луч выше его верха пролетает мимо
constexpr double touch_m = 1e-6;         // пересечение короче этого считается касанием
constexpr double height_slack_m = 1e-4;  // запас на округление высот
constexpr double step_back_m = 1e-3;     // насколько blocked_at отступает от поверхности
constexpr double infinity = std::numeric_limits<double>::infinity();

// Луч как доля пути t от 0 (from) до 1 (to). Считаем в double: во float край бруствера дрожит.
struct Ray {
    double from[3];
    double delta[3];
    double touch = 0.0;  // touch_m в долях пути
    bool is_point = false;

    Ray(Vec3 a, Vec3 b) : from{a.x, a.y, a.z}, delta{double{b.x} - a.x, double{b.y} - a.y, double{b.z} - a.z} {
        const double length = std::hypot(delta[0], delta[1], delta[2]);
        if (length <= touch_m) {
            is_point = true;
            delta[0] = delta[1] = delta[2] = 0.0;
        } else {
            touch = touch_m / length;
        }
    }
    double at(int axis, double t) const { return from[axis] + delta[axis] * t; }
    double lowest(double t0, double t1) const { return std::min(at(2, t0), at(2, t1)); }
};

struct Span {
    double begin = 0.0;
    double end = 1.0;
};

// Через какую грань луч вошёл: -1 или 1 это направление движения по оси, 0 эта ось ни при чём.
struct Face {
    int along[3] = {0, 0, 0};
};

struct Hit {
    double t = infinity;
    Face face;
    Blocker blocker = Blocker::None;
    Material material = Material::Soil;
};

int sign(double value) { return (value > 0.0) - (value < 0.0); }

// Оставляет от span кусок, где координата внутри [low, high). Грань, через которую вошли, пишет в face.
bool clip(const Ray& ray, int axis, double low, double high, Span& span, Face& face) {
    const double delta = ray.delta[axis];
    if (delta == 0.0) return ray.from[axis] >= low && ray.from[axis] < high;
    const double enter = ((delta > 0.0 ? low : high) - ray.from[axis]) / delta;
    const double leave = ((delta > 0.0 ? high : low) - ray.from[axis]) / delta;
    if (enter > span.begin) {
        span.begin = enter;
        face = {};
        face.along[axis] = sign(delta);
    }
    span.end = std::min(span.end, leave);
    return ray.is_point || span.end - span.begin > ray.touch;
}

struct GridSize {
    double cell_m = 0.0;
    std::int64_t columns = 0;
    std::int64_t rows = 0;

    bool has(std::int64_t x, std::int64_t y) const { return x >= 0 && y >= 0 && x < columns && y < rows; }
    std::size_t index(std::int64_t x, std::int64_t y) const { return static_cast<std::size_t>(y * columns + x); }
    static std::int64_t place(double coordinate, double cell, std::int64_t count) {
        return static_cast<std::int64_t>(std::clamp(std::floor(coordinate / cell), -1.0, static_cast<double>(count)));
    }
    std::int64_t column(double x) const { return place(x, cell_m, columns); }
    std::int64_t row(double y) const { return place(y, cell_m, rows); }
};

// Обходит клетки под лучом по порядку. face: через какую грань луч вошёл в начало span. Обе функции возвращают true, чтобы остановиться.
//   visit(x, y, span, face): луч прошёл по клетке.
//   corner(ax, ay, bx, by, t, face): луч прошёл ровно через угол, между клетками a и b.
template <class Visit, class Corner>
void walk(const GridSize& grid, const Ray& ray, Span span, Face face, Visit&& visit, Corner&& corner) {
    std::int64_t x = grid.column(ray.at(0, span.begin));
    std::int64_t y = grid.row(ray.at(1, span.begin));
    const Face entry = face;
    if (ray.is_point) {
        if (grid.has(x, y)) visit(x, y, span, face);
        return;
    }
    const int step_x = sign(ray.delta[0]);
    const int step_y = sign(ray.delta[1]);
    const auto border = [&](int axis, std::int64_t cell, int step) {
        if (step == 0) return infinity;
        return (static_cast<double>(cell + (step > 0 ? 1 : 0)) * grid.cell_m - ray.from[axis]) / ray.delta[axis];
    };
    double t = span.begin;
    while (x >= -1 && y >= -1 && x <= grid.columns && y <= grid.rows) {
        const double next_x = border(0, x, step_x);
        const double next_y = border(1, y, step_y);
        const double next = std::min({next_x, next_y, span.end});
        if (next - t > ray.touch && grid.has(x, y) && visit(x, y, Span{t, next}, face)) return;
        if (next >= span.end) return;
        const bool both = std::abs(next_x - next_y) <= ray.touch;
        const bool cross_x = both || next_x < next_y;
        const bool cross_y = both || !cross_x;
        face = {{cross_x ? step_x : 0, cross_y ? step_y : 0, 0}};
        // Вошёл на карту ровно через угол клетки: одна грань от края карты, вторая от клетки.
        if (next - span.begin <= ray.touch) {
            for (int axis = 0; axis < 3; ++axis) face.along[axis] |= entry.along[axis];
        }
        if (both && next > span.begin && corner(x + step_x, y, x, y + step_y, next, face)) return;
        if (cross_x) x += step_x;
        if (cross_y) y += step_y;
        t = std::max(t, both ? std::max(next_x, next_y) : next);
    }
}

void check(bool ok, const char* message) {
    if (!ok) throw std::invalid_argument(message);
}

class GridTerrain final : public Terrain {
public:
    explicit GridTerrain(const MapDesc& map) : obstacles_(map.obstacles) {
        check(std::isfinite(map.cell_m) && map.cell_m > 0.0f, "размер клетки должен быть больше нуля");
        check(map.tile_cells > 0 && map.tiles_x > 0 && map.tiles_y > 0, "на карте нет участков");
        const auto side = static_cast<std::size_t>(map.tile_cells);
        const auto across = static_cast<std::size_t>(map.tiles_x);
        check(map.tiles.size() == across * static_cast<std::size_t>(map.tiles_y), "число участков не сходится с размером карты");
        cells_ = {map.cell_m, std::int64_t{map.tile_cells} * map.tiles_x, std::int64_t{map.tile_cells} * map.tiles_y};

        for (std::size_t i = 0; i < map.tiles.size(); ++i) {
            const MapTile& tile = map.tiles[i];
            check(tile.x == static_cast<int>(i % across) && tile.y == static_cast<int>(i / across), "участки идут не по порядку");
            check(tile.heights.size() == side * side, "в участке не столько высот, сколько клеток");
            check(std::all_of(tile.heights.begin(), tile.heights.end(), [](float h) { return std::isfinite(h); }),
                  "высота земли не число");
        }
        heights_.reserve(map.tiles.size() * side * side);
        for (std::size_t row = 0; row < side * static_cast<std::size_t>(map.tiles_y); ++row) {
            for (std::size_t tile = 0; tile < across; ++tile) {
                const auto line = map.tiles[row / side * across + tile].heights.begin() + static_cast<std::ptrdiff_t>(row % side * side);
                heights_.insert(heights_.end(), line, line + static_cast<std::ptrdiff_t>(side));
            }
        }
        build_blocks();
    }

    bool contains(Vec2 p) const override { return p.x >= 0.0f && p.y >= 0.0f && p.x < width() && p.y < depth(); }

    float height_at(Vec2 p) const override {
        check(std::isfinite(p.x) && std::isfinite(p.y), "точка на земле не число");
        return heights_[cells_.index(std::clamp<std::int64_t>(cells_.column(p.x), 0, cells_.columns - 1),
                                     std::clamp<std::int64_t>(cells_.row(p.y), 0, cells_.rows - 1))];
    }

    VisibilityAnswer visibility(const VisibilityQuery& query) const override {
        check(is_finite(query.from) && is_finite(query.to), "точка луча не число");
        const Ray ray(query.from, query.to);
        Span on_map;
        Face map_edge;
        if (!clip(ray, 0, 0.0, width(), on_map, map_edge) || !clip(ray, 1, 0.0, depth(), on_map, map_edge)) return {};

        Hit first;
        walk(
            blocks_grid_, ray, on_map, map_edge,
            [&](std::int64_t x, std::int64_t y, Span span, Face) {
                const Block& block = blocks_[blocks_grid_.index(x, y)];
                for (const std::uint32_t id : block.obstacles) hit_obstacle(ray, query.ray, on_map, map_edge, obstacles_[id], first);
                // Запас в 1 мм, чтобы угол на границе блоков попал внутрь обхода клеток.
                const double margin = 1000.0 * ray.touch;
                const Span wide{std::max(on_map.begin, span.begin - margin), std::min(on_map.end, span.end + margin)};
                if (ray.lowest(wide.begin, wide.end) < block.top) hit_ground(ray, wide, wide.begin == on_map.begin ? map_edge : Face{}, first);
                return first.t <= span.end;
            },
            [](auto&&...) { return false; });
        return answer(ray, query.from, first);
    }

    bool has_overhead_cover(Vec3 p) const override {
        check(is_finite(p), "точка не число");
        if (!contains(ground(p))) return false;
        const Block& block = blocks_[blocks_grid_.index(blocks_grid_.column(p.x), blocks_grid_.row(p.y))];
        return std::any_of(block.obstacles.begin(), block.obstacles.end(), [&](std::uint32_t id) {
            const Obstacle& o = obstacles_[id];
            return o.material != Material::Foliage && p.x >= o.min.x && p.x < o.max.x && p.y >= o.min.y && p.y < o.max.y &&
                   double{o.min.z} >= double{p.z} - height_slack_m;
        });
    }

private:
    struct Block {
        float top = -std::numeric_limits<float>::infinity();  // самая высокая клетка блока и каймы в одну клетку
        std::vector<std::uint32_t> obstacles;
    };

    double width() const { return cells_.cell_m * static_cast<double>(cells_.columns); }
    double depth() const { return cells_.cell_m * static_cast<double>(cells_.rows); }

    void build_blocks() {
        blocks_grid_ = {cells_.cell_m * block_cells, (cells_.columns + block_cells - 1) / block_cells,
                        (cells_.rows + block_cells - 1) / block_cells};
        blocks_.resize(static_cast<std::size_t>(blocks_grid_.columns * blocks_grid_.rows));
        for (std::int64_t by = 0; by < blocks_grid_.rows; ++by) {
            for (std::int64_t bx = 0; bx < blocks_grid_.columns; ++bx) {
                float& top = blocks_[blocks_grid_.index(bx, by)].top;
                for (std::int64_t y = by * block_cells - 1; y <= (by + 1) * block_cells; ++y) {
                    for (std::int64_t x = bx * block_cells - 1; x <= (bx + 1) * block_cells; ++x) {
                        if (cells_.has(x, y)) top = std::max(top, heights_[cells_.index(x, y)]);
                    }
                }
            }
        }
        for (std::size_t id = 0; id < obstacles_.size(); ++id) {
            const Obstacle& o = obstacles_[id];
            check(is_finite(o.min) && is_finite(o.max), "граница препятствия не число");
            check(o.min.x < o.max.x && o.min.y < o.max.y && o.min.z < o.max.z, "у препятствия нет толщины");
            check(o.max.x > 0.0f && o.max.y > 0.0f && o.min.x < width() && o.min.y < depth(), "препятствие целиком за краем карты");
            const auto last_x = std::min(blocks_grid_.column(o.max.x), blocks_grid_.columns - 1);
            const auto last_y = std::min(blocks_grid_.row(o.max.y), blocks_grid_.rows - 1);
            for (auto y = std::max<std::int64_t>(blocks_grid_.row(o.min.y), 0); y <= last_y; ++y) {
                for (auto x = std::max<std::int64_t>(blocks_grid_.column(o.min.x), 0); x <= last_x; ++x) {
                    blocks_[blocks_grid_.index(x, y)].obstacles.push_back(static_cast<std::uint32_t>(id));
                }
            }
        }
    }

    static void hit_obstacle(const Ray& ray, RayKind kind, Span span, Face face, const Obstacle& o, Hit& first) {
        if (kind == RayKind::Bullet && o.material == Material::Foliage) return;
        if (!clip(ray, 0, o.min.x, o.max.x, span, face) || !clip(ray, 1, o.min.y, o.max.y, span, face) ||
            !clip(ray, 2, o.min.z, o.max.z, span, face)) {
            return;
        }
        if (span.begin < first.t) first = {span.begin, face, Blocker::Obstacle, o.material};
    }

    void hit_ground(const Ray& ray, Span span, Face entry, Hit& first) const {
        const auto stop = [&](double t, Face face) {
            if (t <= first.t) first = {t, face, Blocker::Ground, Material::Soil};
            return true;
        };
        const auto solid_at = [&](std::int64_t x, std::int64_t y, double z) {
            return cells_.has(x, y) && z < heights_[cells_.index(x, y)] - height_slack_m;
        };
        walk(
            cells_, ray, span, entry,
            [&](std::int64_t x, std::int64_t y, Span cell, Face face) {
                if (!solid_at(x, y, ray.lowest(cell.begin, cell.end))) return false;
                if (solid_at(x, y, ray.at(2, cell.begin))) return stop(cell.begin, face);  // упёрся в стенку
                const double t = (heights_[cells_.index(x, y)] - ray.from[2]) / ray.delta[2];
                return stop(std::clamp(t, cell.begin, cell.end), Face{{0, 0, -1}});  // опустился на верх клетки
            },
            [&](std::int64_t ax, std::int64_t ay, std::int64_t bx, std::int64_t by, double t, Face face) {
                const double z = ray.at(2, t);
                return solid_at(ax, ay, z) && solid_at(bx, by, z) && stop(t, face);
            });
    }

    static VisibilityAnswer answer(const Ray& ray, Vec3 from, const Hit& hit) {
        if (hit.blocker == Blocker::None) return {};
        const auto coordinate = [&](int axis) {
            return static_cast<float>(ray.at(axis, hit.t) - step_back_m * hit.face.along[axis]);
        };
        const Vec3 place = hit.t <= 0.0 ? from : Vec3{coordinate(0), coordinate(1), coordinate(2)};
        return {false, hit.blocker, hit.material, place};
    }

    GridSize cells_;
    std::vector<float> heights_;  // вся карта построчно, без деления на участки
    std::vector<Obstacle> obstacles_;
    GridSize blocks_grid_;
    std::vector<Block> blocks_;
};

}  // namespace

std::unique_ptr<Terrain> make_terrain(const MapDesc& map) { return std::make_unique<GridTerrain>(map); }

}  // namespace callsign
