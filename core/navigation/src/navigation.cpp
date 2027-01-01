#include "callsign/navigation/navigation.hpp"

#include <stdexcept>
#include <string>

#include "cover_finder.hpp"
#include "ground_map.hpp"
#include "route_search.hpp"

namespace callsign {
namespace {

using namespace navigation;

float positive(const ParameterTable& numbers, const char* name) {
    const double value = numbers.at(name).value;
    if (!(value > 0.0)) throw std::invalid_argument(std::string(name) + " должно быть больше нуля");
    return static_cast<float>(value);
}

class GroundNavigation final : public Navigation {
public:
    GroundNavigation(const MapDesc& map, const Terrain& terrain, const BodyShapes& body, const ParameterTable& numbers)
        : terrain_(terrain),
          numbers_{positive(numbers, "climb_cost"),   positive(numbers, "assumed_range_m"), positive(numbers, "shield_reach_m"),
                   positive(numbers, "trench_sides"), positive(numbers, "spot_spacing_m"),  positive(numbers, "edge_m")},
          ground_(map, terrain, body, positive(numbers, "max_wall_m")),
          cover_(map, terrain, ground_, body, numbers_) {}

    std::optional<std::vector<Vec3>> find_path(const PathQuery& query) const override {
        const Vec2 from = ground(query.from), to = ground(query.to);
        if (!terrain_.contains(from) || !terrain_.contains(to)) return std::nullopt;
        const auto route = RouteSearch(ground_, from, numbers_.climb_cost).to(to);
        if (!route) return std::nullopt;
        std::vector<Vec3> path;
        for (const Vec2 p : route->points) path.push_back({p.x, p.y, ground_.height(p)});
        return path;
    }

    std::vector<CoverSpot> find_cover(const CoverQuery& query) const override { return cover_.find(query); }

private:
    const Terrain& terrain_;
    CoverNumbers numbers_;
    GroundMap ground_;
    CoverFinder cover_;
};

}  // namespace

std::unique_ptr<Navigation> make_navigation(const MapDesc& map, const Terrain& terrain, const BodyShapes& body,
                                            const ParameterTable& numbers) {
    return std::make_unique<GroundNavigation>(map, terrain, body, numbers);
}

}  // namespace callsign
