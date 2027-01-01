#include "callsign/terrain/stub.hpp"

namespace callsign {
namespace {

class Stub final : public Terrain {
public:
    explicit Stub(const MapDesc& map) : width_(map.width_m()), depth_(map.depth_m()) {}

    bool contains(Vec2 p) const override { return p.x >= 0.0f && p.y >= 0.0f && p.x < width_ && p.y < depth_; }
    float height_at(Vec2) const override { return 0.0f; }
    VisibilityAnswer visibility(const VisibilityQuery&) const override { return {}; }
    bool has_overhead_cover(Vec3) const override { return false; }

private:
    float width_;
    float depth_;
};

}  // namespace

std::unique_ptr<Terrain> make_stub_terrain(const MapDesc& map) { return std::make_unique<Stub>(map); }

}  // namespace callsign
