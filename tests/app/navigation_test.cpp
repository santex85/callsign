#include <algorithm>
#include <cstdint>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

#include "callsign/app/assemble.hpp"
#include "callsign/loop/battle.hpp"
#include "doctest/doctest.h"

using namespace callsign;

namespace {

// Вместо решения: запоминает, какие укрытия дошли до бойца 0. Боец один, поэтому поток тоже один.
struct Recorder final : DecisionPart {
    std::vector<CoverSpot>* covers;
    explicit Recorder(std::vector<CoverSpot>& out) : covers(&out) {}
    Decision decide(const DecisionInput& input) const override {
        covers->assign(input.covers.begin(), input.covers.end());
        Decision decision;
        decision.keep_current = true;
        return decision;
    }
};

}  // namespace

// Сами путь и укрытия проверяют в tests/navigation, здесь только то, что они подключены к бою.
TEST_CASE("в собранном бою путь обходит стену, а боец под угрозой узнаёт об укрытии, которое видит") {
    const Catalog catalog = make_data_loader()->load_catalog(CALLSIGN_DATA_DIR);
    for (const Side side : {Side::Ours, Side::Theirs}) {
        for (const bool wall : {true, false}) {
            CAPTURE(wall);
            BattleSetup setup = make_empty_battle(1, 0, 1);
            FighterSpec& fighter = setup.fighters[0];
            fighter.side = side;
            fighter.pose.position = {50.0f, 50.0f, 0.0f};
            Threat threat;
            threat.source = Vec3{50.0f, 90.0f, 0.0f};
            threat.direction = {0.0f, 1.0f, 0.0f};
            threat.saved_by.push_back(Protection::Parapet);
            threat.confidence = 1.0f;
            threat.danger = 1.0f;
            fighter.knowledge.threats.push_back(threat);
            if (wall) setup.map.obstacles.push_back({{45.0f, 55.0f, 0.0f}, {55.0f, 55.3f, 2.0f}, Material::Brick});

            Parts parts = assemble_parts({setup.map, catalog, CALLSIGN_DATA_DIR, {}});
            const auto path = parts.navigation->find_path({{50.0f, 50.0f, 0.0f}, {50.0f, 60.0f, 0.0f}});
            REQUIRE(path);
            CHECK((path->size() > 1) == wall);

            std::vector<CoverSpot> covers;
            parts.decision = std::make_unique<Recorder>(covers);
            Battle battle(std::move(setup), std::move(parts), catalog, {});
            battle.step();
            CHECK(covers.empty() != wall);
            for (const CoverSpot& spot : covers) CHECK(spot.position.y < 55.0f);
        }
    }
}
