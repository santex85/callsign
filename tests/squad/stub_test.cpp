#include "callsign/squad/stub.hpp"
#include "doctest/doctest.h"

using namespace callsign;

TEST_CASE("заглушка отделения: командир молчит") {
    const SquadSpec squad{{FighterId{0}, FighterId{1}}, {OrderKind::Take, {50, 50, 0}, 5.0f, RiskLimit::Normal}};
    CHECK(make_stub_squad()->command({{}, {1, 1}, {}, {}, {}, {}, squad, {}}).orders.empty());
}
