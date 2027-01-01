#include "callsign/ballistics/stub.hpp"
#include "doctest/doctest.h"

using namespace callsign;

TEST_CASE("заглушка баллистики: выстрел пропадает") {
    const SpatialIndex nobody;
    const Launch launch;
    const auto result = make_stub_ballistics()->advance({{}, {1, 1}, {{}, nobody, {}}, {}, {&launch, 1}});
    CHECK(result.events.empty());
    CHECK(result.projectiles.flying.empty());
}
