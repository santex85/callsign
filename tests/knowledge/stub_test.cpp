#include "callsign/knowledge/stub.hpp"
#include "doctest/doctest.h"

using namespace callsign;

TEST_CASE("заглушка памяти: помнит только начальное") {
    Knowledge known;
    known.contacts.emplace_back();
    const auto result = make_stub_knowledge()->update({{}, {1, 1}, {}, {}, {}, known, {}});
    CHECK(result.knowledge.contacts.size() == 1);
    CHECK_FALSE(result.sharp_danger);
}
