#include "callsign/terrain/stub.hpp"
#include "doctest/doctest.h"

using namespace callsign;

TEST_CASE("заглушка земли: ровно, всё видно, граница карты известна") {
    const auto terrain = make_stub_terrain(make_flat_map(100.0f, 100.0f));
    CHECK(terrain->contains({0.0f, 99.9f}));
    CHECK_FALSE(terrain->contains({100.0f, 50.0f}));
    CHECK(terrain->height_at({50.0f, 50.0f}) == 0.0f);
    CHECK(terrain->visibility({{1, 1, 1}, {90, 90, 1}}).visible);
    CHECK_FALSE(terrain->has_overhead_cover({1, 1, 0}));
}
