#pragma once

#include <algorithm>
#include <cmath>
#include <optional>
#include <utility>

#include "callsign/contracts/body_shape.hpp"

namespace callsign {

// Тело как коробка, повёрнутая туда, куда боец смотрит. В своих осях: x вперёд, y влево, z вверх от земли.
class BodyBox {
public:
    BodyBox(const Pose& pose, const BodyShape& shape)
        : ground_(pose.position), cos_(std::cos(pose.facing_rad)), sin_(std::sin(pose.facing_rad)), shape_(shape) {}

    const BodyShape& shape() const { return shape_; }
    Vec3 center() const { return ground_ + Vec3{0.0f, 0.0f, 0.5f * shape_.top_m}; }

    Vec3 turn_in(Vec3 v) const { return {v.x * cos_ + v.y * sin_, v.y * cos_ - v.x * sin_, v.z}; }
    Vec3 turn_out(Vec3 v) const { return {v.x * cos_ - v.y * sin_, v.x * sin_ + v.y * cos_, v.z}; }
    Vec3 to_local(Vec3 p) const { return turn_in(p - ground_); }
    Vec3 to_world(Vec3 p) const { return ground_ + turn_out(p); }

    float distance(Vec3 p) const {
        const Vec3 q = to_local(p);
        return length({std::max(std::abs(q.x) - shape_.half_length_m, 0.0f), std::max(std::abs(q.y) - shape_.half_width_m, 0.0f),
                       std::max({-q.z, q.z - shape_.top_m, 0.0f})});
    }

    // Доли отрезка a-b, где он вошёл в тело и вышел.
    std::optional<std::pair<float, float>> crossing(Vec3 a, Vec3 b) const {
        const Vec3 from = to_local(a), along = turn_in(b - a);
        float enter = 0.0f, leave = 1.0f;
        const auto clip = [&](float start, float delta, float low, float high) {
            if (delta == 0.0f) return start >= low && start <= high;
            const float first = (low - start) / delta, second = (high - start) / delta;
            enter = std::max(enter, std::min(first, second));
            leave = std::min(leave, std::max(first, second));
            return enter <= leave;
        };
        if (!clip(from.x, along.x, -shape_.half_length_m, shape_.half_length_m) ||
            !clip(from.y, along.y, -shape_.half_width_m, shape_.half_width_m) || !clip(from.z, along.z, 0.0f, shape_.top_m)) {
            return std::nullopt;
        }
        return std::pair{enter, leave};
    }

    // Что задето на прямой a-b, в своих осях. Поперёк тела берём середину пути, а вдоль тела место входа:
    // лежащему головой к стрелку пуля попадает в голову, а не в туловище.
    Vec3 struck(Vec3 a, Vec3 b, std::pair<float, float> crossed) const {
        const Vec3 entry = to_local(a + (b - a) * crossed.first);
        const Vec3 middle = to_local(a + (b - a) * (0.5f * (crossed.first + crossed.second)));
        return {entry.x, middle.y, middle.z};
    }

    // Самая близкая к телу точка отрезка. Расстояние до коробки вдоль прямой сначала только падает, потом только растёт.
    Vec3 closest_on(Vec3 a, Vec3 b) const {
        float low = 0.0f, high = 1.0f;
        for (int i = 0; i < 24; ++i) {  // точность лучше сантиметра на любом шаге полёта
            const float third = (high - low) / 3.0f;
            if (distance(a + (b - a) * (low + third)) <= distance(a + (b - a) * (high - third))) high -= third;
            else low += third;
        }
        return a + (b - a) * (0.5f * (low + high));
    }

private:
    Vec3 ground_;
    float cos_;
    float sin_;
    BodyShape shape_;
};

}  // namespace callsign
