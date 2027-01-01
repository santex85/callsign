#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <span>
#include <vector>

#include "callsign/contracts/parts.hpp"

namespace callsign::navigation {

// Проходит по квадратам со стороной size_m, над которыми лежит отрезок point + way * t, от начала к концу.
// visit(x, y, t0, t1) возвращает true, чтобы остановиться. Квадраты могут быть и за краем карты.
template <class Visit>
bool along_squares(Vec3 point, Vec3 way, float size_m, Visit&& visit) {
    constexpr float touch_m = 1e-3f;
    const float from[2] = {point.x, point.y}, delta[2] = {way.x, way.y};
    for (float t = 0.0f; t < 1.0f;) {
        float next = 1.0f;
        for (int axis = 0; axis < 2; ++axis) {
            if (delta[axis] == 0.0f) continue;
            const float at = (from[axis] + delta[axis] * t) / size_m;
            const float border = delta[axis] > 0.0f ? std::floor(at + touch_m) + 1.0f : std::ceil(at - touch_m) - 1.0f;
            next = std::min(next, (border * size_m - from[axis]) / delta[axis]);
        }
        next = std::min(std::max(next, t + 1e-6f), 1.0f);
        // Квадрат узнаём по середине куска: на границе округление вернуло бы соседний.
        const float middle = 0.5f * (t + next);
        if (visit(static_cast<int>(std::floor((from[0] + delta[0] * middle) / size_m)),
                  static_cast<int>(std::floor((from[1] + delta[1] * middle) / size_m)), t, next)) {
            return true;
        }
        t = next;
    }
    return false;
}

// Какие препятствия стоят в каждом квадрате карты. Без него каждый вопрос о знакомой преграде обходил бы всю карту.
class ObstacleIndex {
public:
    ObstacleIndex(const std::vector<Obstacle>& obstacles, float width_m, float depth_m)
        : columns_(static_cast<int>(std::ceil(width_m / square_m)) + 1), rows_(static_cast<int>(std::ceil(depth_m / square_m)) + 1) {
        const auto for_each_square = [&](const Obstacle& o, auto&& visit) {
            for (int y = row(o.min.y - spare_m); y <= row(o.max.y + spare_m); ++y) {
                for (int x = column(o.min.x - spare_m); x <= column(o.max.x + spare_m); ++x) visit(at(x, y));
            }
        };
        start_.assign(static_cast<std::size_t>(columns_ * rows_) + 1, 0);
        for (const Obstacle& o : obstacles) for_each_square(o, [&](std::size_t i) { ++start_[i + 1]; });
        for (std::size_t i = 1; i < start_.size(); ++i) start_[i] += start_[i - 1];
        list_.resize(start_.back());
        std::vector<std::uint32_t> cursor(start_.begin(), start_.end() - 1);
        for (std::uint32_t o = 0; o < obstacles.size(); ++o) for_each_square(obstacles[o], [&](std::size_t i) { list_[cursor[i]++] = o; });
    }

    // Номера препятствий, которые стоят рядом с точкой.
    std::span<const std::uint32_t> near(Vec2 p) const { return in_square(column(p.x), row(p.y)); }

    // Препятствия у отрезка. visit(номер) возвращает true, чтобы остановиться. Одно препятствие может прийти дважды.
    template <class Visit>
    bool along(Vec3 point, Vec3 way, Visit&& visit) const {
        return along_squares(point, way, square_m, [&](int x, int y, float, float) {
            const auto list = in_square(std::clamp(x, 0, columns_ - 1), std::clamp(y, 0, rows_ - 1));
            return std::any_of(list.begin(), list.end(), visit);
        });
    }

private:
    static constexpr float square_m = 2.0f;
    static constexpr float spare_m = 0.05f;  // на округление

    int column(float x) const { return std::clamp(static_cast<int>(std::floor(x / square_m)), 0, columns_ - 1); }
    int row(float y) const { return std::clamp(static_cast<int>(std::floor(y / square_m)), 0, rows_ - 1); }
    std::size_t at(int x, int y) const { return static_cast<std::size_t>(y * columns_ + x); }
    std::span<const std::uint32_t> in_square(int x, int y) const {
        return std::span(list_).subspan(start_[at(x, y)], start_[at(x, y) + 1] - start_[at(x, y)]);
    }

    int columns_;
    int rows_;
    std::vector<std::uint32_t> start_;
    std::vector<std::uint32_t> list_;
};

}  // namespace callsign::navigation
