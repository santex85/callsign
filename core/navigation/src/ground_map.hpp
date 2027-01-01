#pragma once

#include <algorithm>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

#include "callsign/contracts/parts.hpp"

namespace callsign::navigation {

using CellId = std::int32_t;
inline constexpr CellId no_cell = -1;

// Что из преград известно тому, кто идёт. Неизвестное для него не существует.
class Belief {
public:
    virtual ~Belief() = default;
    virtual bool knows_box(std::uint32_t box, CellId cell) = 0;  // box: номер препятствия без листвы
    virtual bool knows_ground(CellId cell) = 0;
    virtual Vec2 stand(CellId cell) = 0;  // где он встанет в клетке
};

// Где может пройти человек. Клетки те же, что у земли, ходят от клетки к клетке.
class GroundMap {
public:
    GroundMap(const MapDesc& map, const Terrain& terrain, const BodyShapes& body, double max_wall_m);

    struct Step {
        int dx = 0;
        int dy = 0;
    };
    // Первые четыре и последние четыре это одни и те же направления в обе стороны.
    static constexpr Step steps[8] = {{1, 0}, {0, 1}, {1, 1}, {-1, 1}, {-1, 0}, {0, -1}, {-1, -1}, {1, -1}};

    double cell_m() const { return cell_m_; }
    CellId columns() const { return columns_; }
    CellId rows() const { return rows_; }
    bool has(CellId x, CellId y) const { return x >= 0 && y >= 0 && x < columns_ && y < rows_; }
    CellId id(CellId x, CellId y) const { return y * columns_ + x; }
    CellId cell_at(Vec2 p) const { return id(column(p.x), row(p.y)); }
    Vec2 center(CellId cell) const;
    // Где в клетке стоят: в середине, а если там тесно, то сбоку. Иначе узкая дверь между серединами была бы закрыта.
    // С belief мешает только то, что известно. Стоять негде: середина.
    Vec2 stand(CellId cell, Belief* belief = nullptr) const;
    // В середине клетки стоять тесно или нельзя.
    bool tight(CellId cell) const;
    float height(CellId cell) const { return heights_[static_cast<std::size_t>(cell)]; }
    float height(Vec2 p) const { return height(cell_at(p)); }

    // Клетки с одним номером связаны путём в обе стороны. -1: в клетке стоять нельзя.
    std::int32_t component(CellId cell) const { return components_[static_cast<std::size_t>(cell)]; }
    bool can_step(CellId cell, int direction) const { return (exits_[static_cast<std::size_t>(cell)] >> direction & 1) != 0; }
    // Ровный шаг: ни подъёма, ни тесноты, длина ровно клетка или её диагональ. Таких почти все.
    bool easy_step(CellId cell, int direction) const { return (easy_[static_cast<std::size_t>(cell)] >> direction & 1) != 0; }
    double step_climb(CellId cell, int direction, Belief* belief = nullptr) const;

    // Сколько метров подъёма на прямой a-b. Пусто: по прямой не пройти. С belief мешает только то, что известно.
    // Start говорит, как быть с препятствием, которого тело касается уже в точке a.
    enum class Start {
        Clear,    // нельзя
        Away,     // можно отойти или пройти вдоль, но не ближе, чем стоит
        Squeeze,  // можно и протиснуться боком
    };
    std::optional<double> climb_along(Vec2 a, Vec2 b, Start start = Start::Clear, Belief* belief = nullptr) const;

private:
    struct Box {
        double x0, y0, x1, y1, z0, z1;
    };

    bool can_stand(CellId cell) const;
    // За краем карты ближайшая клетка, как у земли. После clamp число не меньше нуля, и отбросить дробь то же, что floor.
    CellId column(double x) const { return static_cast<CellId>(std::clamp(x / cell_m_, 0.0, columns_ - 1.0)); }
    CellId row(double y) const { return static_cast<CellId>(std::clamp(y / cell_m_, 0.0, rows_ - 1.0)); }
    Vec2 spot(CellId cell, int place) const;
    std::span<const std::uint32_t> boxes_near(CellId cell) const;
    std::optional<double> climb_between(CellId from, CellId to, Belief* belief = nullptr) const;
    std::optional<double> climb_over_corner(CellId from, int dx, int dy, Belief* belief = nullptr) const;
    void find_boxes(const MapDesc& map);
    void find_stands();
    void find_exits();
    void find_components();

    double cell_m_;
    CellId columns_;
    CellId rows_;
    double radius_m_;
    double tall_m_;
    double bent_m_;  // рост пригнувшегося
    double max_wall_m_;
    std::vector<float> heights_;
    std::vector<Box> boxes_;  // препятствия без листвы, в настоящую величину
    std::vector<std::uint32_t> near_start_;  // для каждой клетки: какие препятствия заденет тело, если стоять в ней
    std::vector<std::uint32_t> near_;
    std::vector<std::uint8_t> stands_;  // номер места внутри клетки или no_stand
    std::vector<std::uint8_t> exits_;
    std::vector<std::uint8_t> easy_;
    std::vector<std::int32_t> components_;
};

}  // namespace callsign::navigation
