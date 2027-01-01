#include "callsign/state/stub.hpp"
#include "doctest/doctest.h"

using namespace callsign;

TEST_CASE("заглушка состояния: ничего не меняет") {
    FighterState state;
    state.fear = 0.4f;
    CHECK(make_stub_state()->update({{}, {1, 1}, {}, state, {}, {}, {}}).fear == 0.4f);
}
