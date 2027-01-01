#include "callsign/actions/stub.hpp"
#include "doctest/doctest.h"

using namespace callsign;

TEST_CASE("заглушка действий: стоит на месте, время идёт") {
    Body self;
    self.pose.position = {3, 4, 0};
    ActionProgress progress;
    progress.phase = ActionPhase::Running;
    const auto result = make_stub_actions()->advance({{}, {1, 1}, self, {}, {}, progress});
    CHECK(result.pose.position == self.pose.position);
    CHECK(result.progress.phase == ActionPhase::Running);
    CHECK(result.progress.elapsed_s == doctest::Approx(0.05));
    CHECK(result.launches.empty());
}
