#include <algorithm>
#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <utility>
#include <variant>

#include "callsign/app/assemble.hpp"
#include "callsign/loop/battle.hpp"
#include "doctest/doctest.h"

using namespace callsign;

namespace {

struct Noticed {
    std::mutex lock;
    int enemies = 0;
    int shots = 0;
};

// Вместо памяти: считает, что дошло до головы бойца 0.
struct Counter final : KnowledgePart {
    Noticed* noticed;
    explicit Counter(Noticed& n) : noticed(&n) {}
    KnowledgeResult update(const KnowledgeInput& in) const override {
        if (ground(in.self.position).y < 50.0f) {
            const std::scoped_lock guard(noticed->lock);
            for (const Percept& percept : in.percepts) {
                const auto* seen = std::get_if<SeenFighter>(&percept);
                const auto* heard = std::get_if<HeardSound>(&percept);
                if (seen && seen->side == Side::Theirs) ++noticed->enemies;
                if (heard && heard->kind == SoundKind::Shot) ++noticed->shots;
            }
        }
        return {in.previous, false};
    }
};

}  // namespace

// Сами зрение и слух проверяют в tests/perception, здесь только то, что они подключены к бою.
TEST_CASE("в собранном бою боец видит врага и слышит выстрел") {
    const Catalog catalog = make_data_loader()->load_catalog(CALLSIGN_DATA_DIR);
    BattleSetup setup = make_empty_battle(1, 1, 1);
    const auto rifle = std::find_if(catalog.weapons.begin(), catalog.weapons.end(), [](const WeaponType& w) { return w.name == "АК-74"; });
    REQUIRE(rifle != catalog.weapons.end());
    const WeaponId weapon{static_cast<std::uint32_t>(rifle - catalog.weapons.begin())};
    setup.scripted_launches.push_back({1, {std::nullopt, weapon, {80.0f, 50.0f, 1.0f}, {90.0f, 50.0f, 5.0f}}});
    Parts parts = assemble_parts({setup.map, catalog, CALLSIGN_DATA_DIR, {}});
    Noticed noticed;
    parts.knowledge = std::make_unique<Counter>(noticed);
    Battle battle(std::move(setup), std::move(parts), catalog, {});
    battle.run_seconds(60.0);
    CHECK(noticed.enemies > 0);
    CHECK(noticed.shots == 1);
}
