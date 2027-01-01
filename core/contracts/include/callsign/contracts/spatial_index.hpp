#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <span>
#include <vector>

#include "callsign/contracts/fighter.hpp"

namespace callsign {

// Кто рядом. Нужен, чтобы число проверок не росло как квадрат числа бойцов.
class SpatialIndex {
public:
    // Место в списке bodies должно совпадать с номером бойца.
    void rebuild(std::span<const Body> bodies, float cell_m) {
        positions_.clear();
        for (const Body& body : bodies) positions_.push_back(ground(body.pose.position));
        members_.assign(positions_.size(), 0);
        if (positions_.empty()) return;

        origin_ = positions_.front();
        Vec2 far = origin_;
        for (const Vec2 p : positions_) {
            origin_ = {std::min(origin_.x, p.x), std::min(origin_.y, p.y)};
            far = {std::max(far.x, p.x), std::max(far.y, p.y)};
        }
        // Если бойцы разбросаны очень далеко, клетки укрупняются: память не зависит от размера карты.
        const double limit = 4.0 * static_cast<double>(positions_.size()) + 1024.0;
        cell_ = cell_m;
        while ((std::floor((far.x - origin_.x) / cell_) + 1.0) * (std::floor((far.y - origin_.y) / cell_) + 1.0) > limit) {
            cell_ *= 2.0;
        }
        columns_ = static_cast<std::size_t>((far.x - origin_.x) / cell_) + 1;
        rows_ = static_cast<std::size_t>((far.y - origin_.y) / cell_) + 1;

        starts_.assign(columns_ * rows_ + 1, 0);
        for (const Vec2 p : positions_) ++starts_[cell_of(p) + 1];
        for (std::size_t i = 1; i < starts_.size(); ++i) starts_[i] += starts_[i - 1];
        cursor_.assign(starts_.begin(), starts_.end() - 1);
        for (std::uint32_t id = 0; id < positions_.size(); ++id) members_[cursor_[cell_of(positions_[id])]++] = id;
    }

    // Вызывает visit(FighterId) для всех в круге, включая самого бойца. Порядок всегда один и тот же.
    template <class Visit>
    void for_each_near(Vec2 center, float radius_m, Visit&& visit) const {
        if (positions_.empty() || !(radius_m >= 0.0f)) return;
        const std::size_t left = column_of(center.x - radius_m), right = column_of(center.x + radius_m);
        const std::size_t top = row_of(center.y - radius_m), bottom = row_of(center.y + radius_m);
        for (std::size_t row = top; row <= bottom; ++row) {
            for (std::size_t i = starts_[row * columns_ + left]; i < starts_[row * columns_ + right + 1]; ++i) {
                const Vec2 p = positions_[members_[i]];
                const float dx = p.x - center.x, dy = p.y - center.y;
                if (dx * dx + dy * dy <= radius_m * radius_m) visit(FighterId{members_[i]});
            }
        }
    }

private:
    static std::size_t clamp_index(double value, std::size_t count) {
        return static_cast<std::size_t>(std::clamp(value, 0.0, static_cast<double>(count - 1)));
    }
    std::size_t column_of(float x) const { return clamp_index((x - origin_.x) / cell_, columns_); }
    std::size_t row_of(float y) const { return clamp_index((y - origin_.y) / cell_, rows_); }
    std::size_t cell_of(Vec2 p) const { return row_of(p.y) * columns_ + column_of(p.x); }

    std::vector<Vec2> positions_;
    std::vector<std::uint32_t> members_;
    std::vector<std::size_t> starts_;
    std::vector<std::size_t> cursor_;
    Vec2 origin_;
    double cell_ = 1.0;
    std::size_t columns_ = 1;
    std::size_t rows_ = 1;
};

}  // namespace callsign
