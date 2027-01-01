#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <optional>
#include <stdexcept>

#include "callsign/contracts/fighter.hpp"

namespace callsign {

// Размеры тела над точкой Pose::position, в метрах. Все части берут их только отсюда:
// иначе укрытие, найденное одной частью, не закроет от пули в другой.
struct BodyShape {
    float eye_m = 0.0f;
    float muzzle_m = 0.0f;
    float top_m = 0.0f;          // верх силуэта
    float half_width_m = 0.0f;   // поперёк взгляда
    float half_length_m = 0.0f;  // вдоль взгляда, у лежащего это почти весь рост
};

// Размеры для каждой позы. Числа лежат в data/common/body.toml, загрузчик кладёт их в Catalog::body.
class BodyShapes {
public:
    void set(Stance stance, bool exposed, BodyShape shape) { slot(stance, exposed) = shape; }

    bool contains(Stance stance, bool exposed) const { return slot(stance, exposed).has_value(); }

    bool complete() const {
        return std::all_of(slots_.begin(), slots_.end(), [](const auto& shape) { return shape.has_value(); });
    }

    // Незаданный размер это ошибка, а не ноль.
    const BodyShape& at(Stance stance, bool exposed) const {
        const std::optional<BodyShape>& shape = slot(stance, exposed);
        if (!shape) throw std::out_of_range("не заданы размеры тела");
        return *shape;
    }
    const BodyShape& at(const Pose& pose) const { return at(pose.stance, pose.exposed); }

private:
    static std::size_t index(Stance stance, bool exposed) { return static_cast<std::size_t>(stance) * 2 + (exposed ? 1 : 0); }
    std::optional<BodyShape>& slot(Stance stance, bool exposed) { return slots_.at(index(stance, exposed)); }
    const std::optional<BodyShape>& slot(Stance stance, bool exposed) const { return slots_.at(index(stance, exposed)); }

    std::array<std::optional<BodyShape>, 6> slots_;
};

inline Vec3 eye_position(const BodyShapes& shapes, const Pose& pose) {
    return pose.position + Vec3{0.0f, 0.0f, shapes.at(pose).eye_m};
}

inline Vec3 muzzle_position(const BodyShapes& shapes, const Pose& pose) {
    return pose.position + Vec3{0.0f, 0.0f, shapes.at(pose).muzzle_m};
}

inline Vec3 top_position(const BodyShapes& shapes, const Pose& pose) {
    return pose.position + Vec3{0.0f, 0.0f, shapes.at(pose).top_m};
}

}  // namespace callsign
