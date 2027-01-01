#include "awareness.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

namespace callsign::navigation {
namespace {

constexpr float above_ground_m = 0.05f;  // смотрим чуть выше земли, чтобы взгляд не скользил по ней
constexpr float below_top_m = 0.05f;     // и чуть ниже верха препятствия: над стволом видно то, что за ним, а не его
constexpr float inside_m = 0.02f;

float distance(Vec2 a, Vec2 b) { return std::hypot(a.x - b.x, a.y - b.y); }

// Лежит ли точка на препятствии. Запас на округление луча.
bool touches(const Obstacle& o, Vec3 p) {
    constexpr float slack_m = 2e-3f;
    return p.x >= o.min.x - slack_m && p.x <= o.max.x + slack_m && p.y >= o.min.y - slack_m && p.y <= o.max.y + slack_m &&
           p.z >= o.min.z - slack_m && p.z <= o.max.z + slack_m;
}

}  // namespace

Awareness::Awareness(const Terrain& terrain, const GroundMap& ground, const std::vector<Obstacle>& obstacles,
                     const std::vector<const Obstacle*>& solids, const CoverQuery& query, float reach_m)
    : terrain_(terrain), ground_(ground), obstacles_(obstacles), solids_(solids), query_(query), reach_m_(reach_m) {}

bool Awareness::familiar(Vec2 p) const {
    return std::any_of(query_.familiar.begin(), query_.familiar.end(),
                       [&](const FamiliarArea& area) { return distance(ground(area.center), p) <= area.radius_m; });
}

bool Awareness::sees_point(Vec3 p) const {
    return terrain_.visibility({query_.eye, p + Vec3{0.0f, 0.0f, above_ground_m}, RayKind::Sight}).visible;
}

bool Awareness::knows(CellId cell, const Obstacle* obstacle) {
    const std::uint64_t what = obstacle ? static_cast<std::uint64_t>(obstacle - obstacles_.data()) + 1 : 0;
    const auto [known, fresh] = known_.try_emplace(what << 32 | static_cast<std::uint32_t>(cell), false);
    if (fresh) known->second = familiar(ground_.center(cell)) || sees(cell, obstacle);
    return known->second;
}

// Видна ли преграда в этой клетке: она сама или она же по дороге взгляда к ней. Насыпь и окоп боец узнаёт по ближнему
// к нему боку: дальний бруствер за ближним не виден.
bool Awareness::sees(CellId cell, const Obstacle* obstacle) const {
    const Vec2 center = ground_.center(cell);
    const auto look = [&](Vec3 at) { return terrain_.visibility({query_.eye, at, RayKind::Sight}); };
    if (!obstacle) {
        const VisibilityAnswer seen = look({center.x, center.y, ground_.height(cell) + above_ground_m});
        return seen.visible || (seen.blocker == Blocker::Ground && distance(ground(seen.blocked_at), center) <= reach_m_);
    }
    const float x = std::clamp(center.x, obstacle->min.x, obstacle->max.x), y = std::clamp(center.y, obstacle->min.y, obstacle->max.y);
    const float top = std::max(obstacle->max.z - below_top_m, obstacle->min.z);
    const float bottom = std::min(std::max(obstacle->min.z, ground_.height(cell)) + above_ground_m, top);
    for (const float z : {top, 0.5f * (top + bottom), bottom}) {
        const VisibilityAnswer seen = look({x, y, z});
        if (seen.visible || touches(*obstacle, seen.blocked_at)) return true;
    }
    return false;
}

Vec2 Awareness::stand(CellId cell) {
    if (!ground_.tight(cell)) return ground_.stand(cell);
    const auto known = stands_.find(cell);
    return known != stands_.end() ? known->second : stands_.emplace(cell, ground_.stand(cell, this)).first->second;
}

float Awareness::top(CellId cell) {
    const auto [found, fresh] = tops_.try_emplace(cell, -std::numeric_limits<float>::infinity());
    float& top = found->second;
    if (!fresh) return top;
    if (knows(cell, nullptr)) top = ground_.height(cell);
    const CellId x = cell % ground_.columns(), y = cell / ground_.columns();
    for (const Obstacle* o : solids_) {
        const CellId first = ground_.cell_at(ground(o->min)), last = ground_.cell_at(ground(o->max));
        if (x < first % ground_.columns() || x > last % ground_.columns() || y < first / ground_.columns() || y > last / ground_.columns()) continue;
        if (o->max.z > top && knows(cell, o)) top = o->max.z;
    }
    return top;
}

bool Awareness::knows_roof(Vec3 p) {
    if (familiar(ground(p))) return true;
    return std::any_of(obstacles_.begin(), obstacles_.end(), [&](const Obstacle& o) {
        return o.material != Material::Foliage && p.x >= o.min.x && p.x < o.max.x && p.y >= o.min.y && p.y < o.max.y && o.min.z >= p.z - 1e-3f &&
               knows(ground_.cell_at(ground(p)), &o);
    });
}

bool Awareness::closed(Vec3 point, Vec3 end, RayKind ray, bool at_home) {
    const Vec3 way = end - point;
    const float range = length(way);
    if (range <= 0.0f) return false;
    const Vec3 inside = way * (inside_m / range), onward = way * (static_cast<float>(ground_.cell_m()) / range);
    for (float gone = 0.0f; gone < range;) {
        const VisibilityAnswer hit = terrain_.visibility({point + way * (gone / range), end, ray});
        if (hit.visible) return false;
        // Луч упирается в грань клетки, и сама клетка начинается сразу за ней. Если он начат уже внутри земли, за ней может быть пусто.
        CellId cell = ground_.cell_at(ground(hit.blocked_at + inside));
        if (hit.blocker == Blocker::Ground && ground_.height(cell) < hit.blocked_at.z) cell = ground_.cell_at(ground(hit.blocked_at));
        const bool home = at_home && distance(ground(hit.blocked_at), ground(point)) <= reach_m_;
        if (hit.blocker == Blocker::Ground) {
            if (home || knows(cell, nullptr)) return true;
        } else {
            for (const Obstacle& o : obstacles_) {
                // Ствол стоит внутри листвы. Пулю держит он, и то, что листва видна, о нём не говорит.
                if (ray == RayKind::Bullet && o.material == Material::Foliage) continue;
                if (touches(o, hit.blocked_at) && (home || knows(cell, &o))) return true;
            }
        }
        gone = length(hit.blocked_at + onward - point);
    }
    return false;
}

}  // namespace callsign::navigation
