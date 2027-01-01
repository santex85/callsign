#pragma once

#include "body_box.hpp"
#include "callsign/contracts/catalog.hpp"
#include "callsign/contracts/random.hpp"

namespace callsign {

// Куда попало и насколько тяжело. Что рана делает с бойцом, решает часть «состояние».
class Wounds {
public:
    Wounds() = default;
    explicit Wounds(const ParameterTable& numbers);

    // point в осях тела.
    Wound make(const BodyBox& box, Stance stance, Vec3 point, Random& random) const;

private:
    BodyRegion region(const BodyBox& box, Stance stance, Vec3 point) const;

    float head_m_ = 0.0f;
    float leg_share_ = 0.0f;
    float torso_width_share_ = 0.0f;
    float light_share_ = 0.0f;
    float medium_share_ = 0.0f;
    float heavy_share_ = 0.0f;
    float vital_heavy_factor_ = 0.0f;
    float light_max_ = 0.0f;
    float medium_max_ = 0.0f;
    float bleeding_min_share_ = 0.0f;
};

}  // namespace callsign
