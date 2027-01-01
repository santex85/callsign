#include "callsign/navigation/navigation.hpp"

#include <stdexcept>
#include <string>

#include "cover_finder.hpp"
#include "ground_map.hpp"
#include "rough_map.hpp"
#include "route_search.hpp"

namespace callsign {
namespace {

using namespace navigation;

float positive(const ParameterTable& numbers, const char* name) {
    const double value = numbers.at(name).value;
    if (!(value > 0.0)) throw std::invalid_argument(std::string(name) + " должно быть больше нуля");
    return static_cast<float>(value);
}

// Дальний путь ищется кусками: точно до места в стольких метрах впереди, дальше на глаз.
constexpr double stretch_m = 30.0;
constexpr double goal_gap_m = 6.0;  // обещано не меньше пяти, с запасом

class GroundNavigation final : public Navigation {
public:
    GroundNavigation(const MapDesc& map, const Terrain& terrain, const BodyShapes& body, const ParameterTable& numbers)
        : terrain_(terrain),
          numbers_{positive(numbers, "climb_cost"),   positive(numbers, "assumed_range_m"), positive(numbers, "shield_reach_m"),
                   positive(numbers, "trench_sides"), positive(numbers, "spot_spacing_m"),  positive(numbers, "edge_m")},
          ground_(map, terrain, body, positive(numbers, "max_wall_m")),
          rough_(ground_, numbers_.climb_cost),
          cover_(map, terrain, ground_, body, numbers_) {}

    std::optional<std::vector<Vec3>> find_path(const PathQuery& query) const override {
        const Vec2 from = ground(query.from), to = ground(query.to);
        if (!terrain_.contains(from) || !terrain_.contains(to)) return std::nullopt;
        return on_ground(RouteSearch(ground_, from, numbers_.climb_cost).to(to));
    }

    std::optional<std::vector<Vec3>> find_path_start(const PathQuery& query) const override {
        const Vec2 from = ground(query.from), to = ground(query.to);
        if (!terrain_.contains(from) || !terrain_.contains(to)) return std::nullopt;
        RouteSearch search(ground_, from, numbers_.climb_cost);
        if (const auto straight = search.straight_to(to)) return on_ground(straight);
        const std::vector<CellId> ends = search.end_cells(to);
        if (ends.empty()) return std::nullopt;
        const auto place = rough_.ahead(search.start_cells(), ends, to, stretch_m, goal_gap_m);
        return on_ground(search.to(place.value_or(to)));
    }

    std::vector<CoverSpot> find_cover(const CoverQuery& query) const override { return cover_.find(query); }

private:
    std::optional<std::vector<Vec3>> on_ground(const std::optional<Route>& route) const {
        if (!route) return std::nullopt;
        std::vector<Vec3> path;
        for (const Vec2 p : route->points) path.push_back({p.x, p.y, ground_.height(p)});
        return path;
    }

    const Terrain& terrain_;
    CoverNumbers numbers_;
    GroundMap ground_;
    RoughMap rough_;
    CoverFinder cover_;
};

}  // namespace

std::unique_ptr<Navigation> make_navigation(const MapDesc& map, const Terrain& terrain, const BodyShapes& body,
                                            const ParameterTable& numbers) {
    return std::make_unique<GroundNavigation>(map, terrain, body, numbers);
}

}  // namespace callsign
