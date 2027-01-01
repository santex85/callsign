#include "callsign/journal/stub.hpp"
#include "doctest/doctest.h"

using namespace callsign;

TEST_CASE("заглушка журнала: принимает весь бой") {
    const auto journal = make_stub_journal();
    journal->begin({}, {});
    journal->record({});
    CHECK_NOTHROW(journal->finish());
}
