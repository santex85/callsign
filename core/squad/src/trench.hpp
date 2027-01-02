#pragma once

#include <vector>

#include "picture.hpp"
#include "reports.hpp"

namespace callsign {

// Свой окоп как ломаная: место в нём это сколько метров от левого края.
class TrenchLine {
public:
    explicit TrenchLine(const std::vector<Vec3>& bends) : bends_(bends) {}

    float length_m() const { return upto(bends_.size()); }

    // Сколько метров от края до ближайшей к этому месту точки окопа и далеко ли оно от окопа.
    struct Spot {
        float along_m = 0.0f;
        float off_m = 1e9f;
    };
    Spot nearest(Vec3 place) const {
        Spot best;
        for (std::size_t k = 0; k + 1 < bends_.size(); ++k) {
            const float off = distance_to_way(place, bends_[k], bends_[k + 1]);
            if (off >= best.off_m) continue;
            const Vec3 way = bends_[k + 1] - bends_[k], to = place - bends_[k];
            const float metres = flat_distance(bends_[k], bends_[k + 1]);
            best = {upto(k + 1) + std::clamp((to.x * way.x + to.y * way.y) / metres, 0.0f, metres), off};
        }
        return best;
    }

    Vec3 at(float along_m) const {
        for (std::size_t k = 0; k + 1 < bends_.size(); ++k) {
            const float metres = flat_distance(bends_[k], bends_[k + 1]);
            if (along_m <= metres || k + 2 == bends_.size()) return bends_[k] + (bends_[k + 1] - bends_[k]) * std::clamp(along_m / metres, 0.0f, 1.0f);
            along_m -= metres;
        }
        return bends_.front();
    }

private:
    float upto(std::size_t bend) const {
        float metres = 0.0f;
        for (std::size_t k = 1; k < bend; ++k) metres += flat_distance(bends_[k - 1], bends_[k]);
        return metres;
    }

    const std::vector<Vec3>& bends_;
};

}  // namespace callsign
