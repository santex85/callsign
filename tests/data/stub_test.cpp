#include "callsign/data/stub.hpp"
#include "doctest/doctest.h"

using namespace callsign;

TEST_CASE("заглушка данных: пусто и ровная карта") {
    const auto data = make_stub_data();
    CHECK(data->load_parameters("x").all().empty());
    CHECK(data->load_catalog("x").weapons.empty());
    CHECK(data->load_fighters("x", {}).empty());
    CHECK(data->load_map("x").width_m() == 100.0f);
}
