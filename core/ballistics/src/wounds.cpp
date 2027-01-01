#include "wounds.hpp"

namespace callsign {

Wounds::Wounds(const ParameterTable& numbers) {
    const auto read = [&](const char* name) { return static_cast<float>(numbers.at(name).value); };
    head_m_ = read("head_m");
    leg_share_ = read("leg_share");
    torso_width_share_ = read("torso_width_share");
    light_share_ = read("light_wound_share");
    medium_share_ = read("medium_wound_share");
    heavy_share_ = read("heavy_wound_share");
    vital_heavy_factor_ = read("vital_heavy_factor");
    light_max_ = read("light_severity_max");
    medium_max_ = read("medium_severity_max");
    bleeding_min_share_ = read("bleeding_min_share");
}

BodyRegion Wounds::region(const BodyBox& box, Stance stance, Vec3 point) const {
    const BodyShape& shape = box.shape();
    // Сколько от ног до макушки: у лежащего это вдоль земли, головой вперёд.
    const bool lying = stance == Stance::Prone;
    const float whole = lying ? 2.0f * shape.half_length_m : shape.top_m;
    const float from_feet = lying ? point.x + shape.half_length_m : point.z;
    if (from_feet > whole - head_m_) return BodyRegion::Head;
    if (from_feet < whole * leg_share_) return BodyRegion::Leg;
    return std::abs(point.y) > torso_width_share_ * shape.half_width_m ? BodyRegion::Arm : BodyRegion::Torso;
}

Wound Wounds::make(const BodyBox& box, Stance stance, Vec3 point, Random& random) const {
    Wound wound;
    wound.region = region(box, stance, point);
    const bool vital = wound.region == BodyRegion::Head || wound.region == BodyRegion::Torso;
    const float heavy = heavy_share_ * (vital ? vital_heavy_factor_ : 1.0f);
    const float pick = random.unit() * (light_share_ + medium_share_ + heavy);
    if (pick < light_share_) wound.severity = random.between(0.0f, light_max_);
    else if (pick < light_share_ + medium_share_) wound.severity = random.between(light_max_, medium_max_);
    else wound.severity = random.between(medium_max_, 1.0f);
    wound.bleeding = wound.severity * random.between(bleeding_min_share_, 1.0f);
    return wound;
}

}  // namespace callsign
