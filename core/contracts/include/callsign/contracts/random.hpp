#pragma once

#include <cstdint>

#include "callsign/contracts/clock.hpp"
#include "callsign/contracts/ids.hpp"

namespace callsign {

// Случайные числа. Генератор PCG32 (M. O'Neill, pcg-random.org), сверен с опубликованным образцом.
// std::uniform_* не берём: стандарт не обещает одинаковых чисел на разных компиляторах.
class Random {
public:
    Random(std::uint64_t seed, std::uint64_t sequence) : increment_((sequence << 1u) | 1u) {
        next();
        state_ += seed;
        next();
    }

    std::uint32_t next() {
        const std::uint64_t old = state_;
        state_ = old * 6364136223846793005ULL + increment_;
        const auto shifted = static_cast<std::uint32_t>(((old >> 18u) ^ old) >> 27u);
        const auto turn = static_cast<std::uint32_t>(old >> 59u);
        return (shifted >> turn) | (shifted << ((32u - turn) & 31u));
    }

    // Число от 0 включительно до 1 не включительно.
    float unit() { return static_cast<float>(next() >> 8u) * 0x1.0p-24f; }

    float between(float low, float high) { return low + (high - low) * unit(); }

    bool chance(float probability) { return unit() < probability; }

private:
    std::uint64_t state_ = 0;
    std::uint64_t increment_;
};

// Кому нужны случайные числа. Новые значения добавлять в конец, старые не переставлять.
// People: какими людьми заселить бой, берётся один раз на шаге 0. Turn: кому первому, когда на всех за шаг времени не хватает.
enum class RandomUse : std::uint8_t { Perception, Knowledge, State, Decision, Actions, Ballistics, Turn, Squad, People };

// У каждого бойца своя последовательность, и у каждой части внутри бойца тоже своя.
// Она выводится из (зерно боя, боец, часть, шаг), поэтому не зависит от порядка потоков,
// а лишний бросок в одной части не сдвигает числа в другой.
class RandomSource {
public:
    RandomSource(std::uint64_t battle_seed, Tick tick) : seed_(battle_seed), tick_(tick) {}

    Random stream(RandomUse use, FighterId fighter) const { return stream(use, fighter.value); }

    Random stream(RandomUse use, std::uint64_t owner) const {
        std::uint64_t h = mix(seed_);
        h = mix(h ^ static_cast<std::uint64_t>(tick_));
        h = mix(h ^ owner);
        h = mix(h ^ static_cast<std::uint64_t>(use));
        return {h, mix(h)};
    }

private:
    // SplitMix64 (S. Vigna, общественное достояние).
    static std::uint64_t mix(std::uint64_t x) {
        x += 0x9e3779b97f4a7c15ULL;
        x = (x ^ (x >> 30u)) * 0xbf58476d1ce4e5b9ULL;
        x = (x ^ (x >> 27u)) * 0x94d049bb133111ebULL;
        return x ^ (x >> 31u);
    }

    std::uint64_t seed_;
    Tick tick_;
};

}  // namespace callsign
