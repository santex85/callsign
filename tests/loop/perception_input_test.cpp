// Что цикл отдаёт зрению: память самого бойца и дымку.

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <limits>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <vector>

#include "callsign/loop/battle.hpp"
#include "doctest/doctest.h"
#include "lively_parts.hpp"

using namespace callsign;

namespace {

struct Got {
    std::uint32_t owner = 0;
    std::uint32_t remembered = 0;  // next_contact_id из памяти, которую дали
    float haze_visibility_m = 0.0f;
};

struct Eyes final : Perception {
    std::vector<Got>* got;
    std::mutex* lock;
    std::vector<Percept> observe(const PerceptionInput& in) const override {
        const std::scoped_lock guard(*lock);
        REQUIRE(in.known != nullptr);
        got->push_back({in.self.id.value, in.known->next_contact_id, in.world.environment.haze_visibility_m});
        return {};
    }
};

// Каждый шаг прибавляет единицу: видно, чья это память и с какого шага.
struct Counting final : KnowledgePart {
    KnowledgeResult update(const KnowledgeInput& in) const override {
        KnowledgeResult result{in.previous, false};
        ++result.knowledge.next_contact_id;
        return result;
    }
};

}  // namespace

TEST_CASE("зрение получает память этого же бойца после прошлого шага") {
    std::vector<Got> got;
    std::mutex lock;
    Parts parts = lively::make_parts();
    auto eyes = std::make_unique<Eyes>();
    eyes->got = &got;
    eyes->lock = &lock;
    parts.perception = std::move(eyes);
    parts.knowledge = std::make_unique<Counting>();
    BattleSetup setup = lively::make_setup(16, 5);
    setup.environment.haze_visibility_m = 80.0f;
    for (std::uint32_t i = 0; i < setup.fighters.size(); ++i) setup.fighters[i].knowledge.next_contact_id = 1000 * i;
    LoopSettings settings;
    settings.threads = 4;
    Battle battle(std::move(setup), std::move(parts), lively::make_catalog(), settings);

    for (std::uint32_t tick = 0; tick < 5; ++tick) {
        got.clear();
        battle.step();
        REQUIRE_FALSE(got.empty());
        for (const Got& each : got) {
            CHECK(each.remembered == 1000 * each.owner + tick);
            CHECK(each.haze_visibility_m == 80.0f);
        }
    }
}

TEST_CASE("неверная дымка: бой не начинается") {
    for (const float wrong : {-1.0f, std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::infinity()}) {
        BattleSetup setup = lively::make_setup(2, 5);
        setup.environment.haze_visibility_m = wrong;
        CHECK_THROWS_AS(Battle(std::move(setup), lively::make_parts(), lively::make_catalog(), {}), std::invalid_argument);
    }
}

TEST_CASE("список стрелявших совпадает с отметками на телах") {
    struct Watcher final : Perception {
        std::atomic<int>* shots;
        std::vector<Percept> observe(const PerceptionInput& in) const override {
            std::vector<FighterId> fired;
            for (const Body& body : in.world.bodies) {
                if (body.fired) fired.push_back(body.id);
            }
            if (!std::equal(fired.begin(), fired.end(), in.world.shooters.begin(), in.world.shooters.end())) {
                throw std::logic_error("список стрелявших не тот");
            }
            *shots += static_cast<int>(fired.size());
            return lively::Perception{}.observe(in);
        }
    };
    std::atomic<int> shots = 0;
    Parts parts = lively::make_parts();
    auto watcher = std::make_unique<Watcher>();
    watcher->shots = &shots;
    parts.perception = std::move(watcher);
    Battle battle(lively::make_setup(40, 5), std::move(parts), lively::make_catalog(), {});
    for (int i = 0; i < 200; ++i) battle.step();
    CHECK(shots > 0);
}
