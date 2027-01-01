#include "callsign/navigation/stub.hpp"

namespace callsign {
namespace {

class Stub final : public Navigation {
public:
    std::optional<std::vector<Vec3>> find_path(const PathQuery& query) const override {
        return std::vector<Vec3>{query.to};
    }
    std::vector<CoverSpot> find_cover(const CoverQuery&) const override { return {}; }
};

}  // namespace

std::unique_ptr<Navigation> make_stub_navigation() { return std::make_unique<Stub>(); }

}  // namespace callsign
