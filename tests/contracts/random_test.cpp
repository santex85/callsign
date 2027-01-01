#include <set>

#include "callsign/contracts/random.hpp"
#include "doctest/doctest.h"

using namespace callsign;

TEST_CASE("PCG32 совпадает с образцом автора") {
    // https://github.com/imneme/pcg-cpp/blob/master/test-high/expected/check-pcg32.out
    Random random(42, 54);
    for (const std::uint32_t expected : {0xa15c02b7u, 0x7b47f409u, 0xba1d3330u, 0x83d2f293u, 0xbfa4784bu, 0xcbed606eu}) {
        CHECK(random.next() == expected);
    }
}

TEST_CASE("у каждого бойца, части и шага своя последовательность") {
    std::set<std::uint64_t> first;
    int streams = 0;
    for (std::uint64_t seed : {1u, 2u}) {
        for (Tick tick = 0; tick < 20; ++tick) {
            for (std::uint32_t fighter = 0; fighter < 50; ++fighter) {
                for (RandomUse use : {RandomUse::Perception, RandomUse::Decision, RandomUse::Ballistics}) {
                    Random random = RandomSource(seed, tick).stream(use, FighterId{fighter});
                    const std::uint64_t high = random.next();
                    first.insert(high << 32u | random.next());
                    ++streams;
                }
            }
        }
    }
    CHECK(first.size() == static_cast<std::size_t>(streams));
}

TEST_CASE("та же последовательность повторяется") {
    Random a = RandomSource(7, 100).stream(RandomUse::State, FighterId{3});
    Random b = RandomSource(7, 100).stream(RandomUse::State, FighterId{3});
    for (int i = 0; i < 100; ++i) CHECK(a.next() == b.next());
}

TEST_CASE("unit лежит от 0 до 1 и в среднем около половины") {
    Random random(1, 1);
    double sum = 0.0;
    for (int i = 0; i < 100000; ++i) {
        const float value = random.unit();
        REQUIRE(value >= 0.0f);
        REQUIRE(value < 1.0f);
        sum += static_cast<double>(value);
    }
    CHECK(sum / 100000 == doctest::Approx(0.5).epsilon(0.02));
}
