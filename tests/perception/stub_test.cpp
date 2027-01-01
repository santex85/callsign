#include "callsign/perception/stub.hpp"
#include "doctest/doctest.h"

using namespace callsign;

TEST_CASE("заглушка зрения: ничего не замечает") {
    const SpatialIndex nobody;
    const Sound sound;
    CHECK(make_stub_perception()->observe({{}, {1, 1}, {{}, nobody, {}}, {}, {}, {}, {}, {&sound, 1}}).empty());
}
