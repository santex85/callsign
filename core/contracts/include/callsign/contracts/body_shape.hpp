#pragma once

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

// Числа временные: это прикидка, источника нет.
// Стоящий в окопе глубиной 1,1 м с бруствером 0,55 м скрыт целиком, а поднявшись, видит и стреляет поверх.
constexpr BodyShape body_shape(Stance stance, bool exposed) {
    switch (stance) {
        case Stance::Standing:
            return exposed ? BodyShape{1.72f, 1.68f, 1.85f, 0.25f, 0.25f} : BodyShape{1.50f, 1.40f, 1.63f, 0.25f, 0.25f};
        case Stance::Crouching:
            return exposed ? BodyShape{1.15f, 1.10f, 1.28f, 0.25f, 0.35f} : BodyShape{0.85f, 0.75f, 0.98f, 0.25f, 0.35f};
        case Stance::Prone:
            return exposed ? BodyShape{0.35f, 0.30f, 0.48f, 0.25f, 0.85f} : BodyShape{0.15f, 0.12f, 0.28f, 0.25f, 0.85f};
    }
    throw std::invalid_argument("неизвестная поза");
}

inline Vec3 eye_position(const Pose& pose) {
    return pose.position + Vec3{0.0f, 0.0f, body_shape(pose.stance, pose.exposed).eye_m};
}

inline Vec3 muzzle_position(const Pose& pose) {
    return pose.position + Vec3{0.0f, 0.0f, body_shape(pose.stance, pose.exposed).muzzle_m};
}

inline Vec3 top_position(const Pose& pose) {
    return pose.position + Vec3{0.0f, 0.0f, body_shape(pose.stance, pose.exposed).top_m};
}

}  // namespace callsign
