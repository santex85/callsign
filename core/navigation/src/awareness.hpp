#pragma once

#include <cstdint>
#include <unordered_map>
#include <vector>

#include "callsign/contracts/parts.hpp"
#include "ground_map.hpp"
#include "obstacle_index.hpp"

namespace callsign::navigation {

// Что боец знает о местности в одном запросе: видит с места или помнит из familiar. Преграду, о которой он не знает,
// считаем отсутствующей: иначе он узнал бы о ней из ответа.
// Про каждую преграду отвечаем одинаково, кто бы и в каком порядке ни спросил: смотрим на неё в середине клетки,
// а не в точке, куда попал луч.
class Awareness final : public Belief {
public:
    // solids: препятствия без листвы в том же порядке, что у GroundMap.
    Awareness(const Terrain& terrain, const GroundMap& ground, const std::vector<Obstacle>& obstacles,
              const std::vector<const Obstacle*>& solids, const ObstacleIndex& index, const CoverQuery& query, float reach_m);

    bool familiar(Vec2 p) const;
    bool sees_point(Vec3 p) const;
    // obstacle пуст: преграда это земля.
    bool knows(CellId cell, const Obstacle* obstacle);
    bool knows_box(std::uint32_t box, CellId cell) override { return knows(cell, solids_[box]); }
    bool knows_ground(CellId cell) override { return knows(cell, nullptr); }
    Vec2 stand(CellId cell) override;
    // Верх известной земли и известных препятствий в клетке.
    float top(CellId cell);
    bool knows_roof(Vec3 p);
    // Остановит ли луч то, о чём боец знает. Незнакомое пропускаем, будто его нет.
    // at_home: рядом с point боец знает всё, потому что это знакомое место.
    bool closed(Vec3 point, Vec3 end, RayKind ray, bool at_home);

private:
    bool sees(CellId cell, const Obstacle* obstacle) const;
    bool crosses_known(Vec3 point, Vec3 way, RayKind ray);

    const Terrain& terrain_;
    const GroundMap& ground_;
    const std::vector<Obstacle>& obstacles_;
    const std::vector<const Obstacle*>& solids_;
    const ObstacleIndex& index_;
    const CoverQuery& query_;
    float reach_m_;
    std::unordered_map<std::uint64_t, bool> known_;
    std::unordered_map<CellId, Vec2> stands_;
    std::unordered_map<CellId, float> tops_;
};

}  // namespace callsign::navigation
