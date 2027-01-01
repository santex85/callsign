#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <optional>
#include <span>
#include <vector>

#include "callsign/contracts/body_shape.hpp"
#include "callsign/contracts/parts.hpp"

namespace callsign {

// Тело сверху: отрезок вдоль тела с закруглением в полуширину. У стоящего это круг.
struct Footprint {
    Vec2 center;
    Vec2 half;  // от середины до конца отрезка
    float radius = 0.0f;

    // Как далеко тело выступает в сторону n.
    float reach(Vec2 n) const { return center.x * n.x + center.y * n.y + std::abs(half.x * n.x + half.y * n.y) + radius; }
};

inline Footprint footprint(const BodyShapes& shapes, const Pose& pose) {
    const BodyShape& shape = shapes.at(pose);
    const float half = std::max(shape.half_length_m - shape.half_width_m, 0.0f);
    return {ground(pose.position), {std::cos(pose.facing_rad) * half, std::sin(pose.facing_rad) * half}, shape.half_width_m};
}

struct Spacing {
    float gap_m = 0.0f;  // меньше нуля: тела перекрываются на столько
    Vec2 towards;        // от первого ко второму, длина 1
};

// Какое расстояние между телами и в какую сторону второе.
inline Spacing spacing(const Footprint& a, const Footprint& b, bool first_is_lower) {
    const auto nearest = [](Vec2 p, const Footprint& f) -> Vec2 {
        const float length2 = f.half.x * f.half.x + f.half.y * f.half.y;
        const float t = length2 > 0.0f ? std::clamp(((p.x - f.center.x) * f.half.x + (p.y - f.center.y) * f.half.y) / length2, -1.0f, 1.0f) : 0.0f;
        return {f.center.x + f.half.x * t, f.center.y + f.half.y * t};
    };
    const auto end = [](const Footprint& f, float sign) { return Vec2{f.center.x + sign * f.half.x, f.center.y + sign * f.half.y}; };
    float best = std::numeric_limits<float>::infinity();
    Vec2 way;
    const auto consider = [&](Vec2 from, Vec2 to) {
        const Vec2 d{to.x - from.x, to.y - from.y};
        const float length = std::hypot(d.x, d.y);
        if (length < best) best = length, way = d;
    };
    for (const float sign : {-1.0f, 1.0f}) {
        consider(end(a, sign), nearest(end(a, sign), b));
        consider(nearest(end(b, sign), a), end(b, sign));
    }
    const auto side = [](Vec2 from, Vec2 to, Vec2 p) { return (to.x - from.x) * (p.y - from.y) - (to.y - from.y) * (p.x - from.x); };
    const bool crossed = side(end(a, -1), end(a, 1), end(b, -1)) * side(end(a, -1), end(a, 1), end(b, 1)) < 0.0f &&
                         side(end(b, -1), end(b, 1), end(a, -1)) * side(end(b, -1), end(b, 1), end(a, 1)) < 0.0f;
    if (crossed) best = 0.0f;
    if (crossed || best < 1e-4f) way = {b.center.x - a.center.x, b.center.y - a.center.y};
    float length = std::hypot(way.x, way.y);
    // Ровно друг на друге: расходятся в разные стороны, в какую кому, решает номер.
    if (length < 1e-4f) way = {first_is_lower ? 1.0f : -1.0f, 0.0f}, length = 1.0f;
    return {best - a.radius - b.radius, {way.x / length, way.y / length}};
}

// Кто мешает бойцу на этом шаге. Положения прошлого шага, у всех одинаковые, поэтому бой не зависит от порядка.
// Каждому разрешено занять не больше половины просвета до соседа. Если так делают оба, их тела не встретятся,
// куда бы каждый ни пошёл, и уступать никто никому не обязан.
class Crowd {
public:
    Crowd(const BodyShapes& shapes, const ActionInput& in) : shapes_(shapes), id_(in.self.id) {
        const float low = in.self.pose.position.z, high = low + shapes.at(Stance::Standing, false).top_m;
        for (const Neighbour& n : in.neighbours) {
            const float floor = n.pose.position.z;
            if (floor >= high || floor + shapes.at(n.pose).top_m <= low) continue;
            people_.push_back({footprint(shapes, n.pose), n.id, n.condition == Condition::Active});
        }
        if (people_.empty()) return;
        const Footprint mine = footprint(shapes, in.self.pose);
        for (const Person& person : people_) {
            if (!person.active) continue;  // через лежащих без сил проходят
            const Spacing s = space(mine, person);
            barriers_.push_back({s.towards, mine.reach(s.towards) + std::max(0.5f * s.gap_m, 0.0f)});
        }
    }

    bool empty() const { return people_.empty(); }

    // Сколько можно пройти из этой позы в сторону way, не больше wanted_m.
    float room(const Pose& pose, Vec2 way, float wanted_m) const {
        const Footprint mine = footprint(shapes_, pose);
        float most = wanted_m;
        for (const Barrier& b : barriers_) {
            const float towards = b.normal.x * way.x + b.normal.y * way.y;
            if (towards <= 0.01f) continue;  // вдоль соседа, миллиметры не в счёт
            most = std::min(most, std::max(b.limit - mine.reach(b.normal), 0.0f) / towards);
        }
        return most;
    }

    // С какой стороны обходить того, кто мешает больше всех: 1 слева, -1 справа. С той, где он меньше выступает,
    // а если стоит почти ровно впереди, то справа: так встречные расходятся, а не танцуют друг перед другом.
    float side(Vec2 way) const {
        float most = 0.0f, across = 0.0f;
        for (const Barrier& b : barriers_) {
            const float towards = b.normal.x * way.x + b.normal.y * way.y;
            if (towards > most) most = towards, across = way.x * b.normal.y - way.y * b.normal.x;
        }
        return across < -0.1f ? 1.0f : -1.0f;
    }

    // Помещается ли тело в этой позе, не заходя за половину просвета. Тому, кто уже на ком-то, хуже делать нельзя.
    bool fits(const Pose& pose) const {
        const Footprint mine = footprint(shapes_, pose);
        return std::all_of(barriers_.begin(), barriers_.end(), [&](const Barrier& b) { return mine.reach(b.normal) <= b.limit + 1e-3f; });
    }

    // Самое глубокое перекрытие в этой позе, ноль: никого не задевает.
    float overlap(const Pose& pose, bool active_only = false) const {
        const Footprint mine = footprint(shapes_, pose);
        float deepest = 0.0f;
        for (const Person& person : people_) {
            if (active_only && !person.active) continue;
            deepest = std::max(deepest, -space(mine, person).gap_m);
        }
        return deepest;
    }

    // Куда и на сколько сдвинуться, чтобы в этой позе никого не задевать. Живой сосед отодвинется на столько же.
    Vec2 push(const Pose& pose) const {
        const Footprint mine = footprint(shapes_, pose);
        Vec2 sum;
        for (const Person& person : people_) {
            const Spacing s = space(mine, person);
            if (s.gap_m >= 0.0f) continue;
            const float share = (person.active ? 0.5f : 1.0f) * -s.gap_m + 0.01f;
            sum.x -= s.towards.x * share;
            sum.y -= s.towards.y * share;
        }
        return sum;
    }

private:
    struct Person {
        Footprint body;
        FighterId id;
        bool active = true;
    };
    struct Barrier {
        Vec2 normal;
        float limit;  // дальше в эту сторону тело выступать не должно
    };

    Spacing space(const Footprint& mine, const Person& person) const { return spacing(mine, person.body, id_.value < person.id.value); }

    const BodyShapes& shapes_;
    FighterId id_;
    std::vector<Person> people_;
    std::vector<Barrier> barriers_;
};

}  // namespace callsign
