#include "callsign/decision/stub.hpp"
#include "doctest/doctest.h"

using namespace callsign;

TEST_CASE("заглушка решения: ждёт и называет причину") {
    const auto decision = make_stub_decision()->decide({{}, {1, 1}, {}, {}, {}, {}, {}, {}, {}});
    CHECK(decision.action.kind == ActionKind::Wait);
    CHECK_FALSE(decision.reason.text.empty());
}
