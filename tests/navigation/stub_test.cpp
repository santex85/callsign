#include "callsign/navigation/stub.hpp"
#include "doctest/doctest.h"

using namespace callsign;

TEST_CASE("заглушка пути: прямая линия, укрытий нет") {
    const auto navigation = make_stub_navigation();
    const auto path = navigation->find_path({{0, 0, 0}, {5, 5, 0}});
    REQUIRE(path.has_value());
    CHECK(*path == std::vector<Vec3>{{5, 5, 0}});
    CHECK(navigation->find_cover({{0, 0, 0}, {}, {}, {}, 30.0f, 8}).empty());
}
