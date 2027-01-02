#include <algorithm>
#include <filesystem>
#include <utility>
#include <vector>

#include "callsign/app/assemble.hpp"
#include "callsign/loop/battle.hpp"
#include "doctest/doctest.h"

using namespace callsign;

namespace {

const Catalog& catalog() {
    static const Catalog all = make_data_loader()->load_catalog(CALLSIGN_DATA_DIR);
    return all;
}

// Бойцы прототипа подряд, по кругу, в одном ряду через step_m. Имена в бою свои.
BattleSetup people_in_row(std::size_t count, float step_m) {
    const auto people = make_data_loader()->load_fighters(std::filesystem::path(CALLSIGN_DATA_DIR) / "common/fighters.toml", catalog());
    BattleSetup setup;
    setup.seed = 1;
    setup.map = make_flat_map(100.0f, 100.0f);
    for (std::size_t i = 0; i < count; ++i) {
        FighterSpec fighter = people[i % people.size()];
        fighter.name = "Свой " + std::to_string(i + 1);
        fighter.pose.position = {5.0f + step_m * static_cast<float>(i), 50.0f, 0.0f};
        setup.fighters.push_back(std::move(fighter));
    }
    return setup;
}

}  // namespace

TEST_CASE("каждый находит друга в своём отделении, а не такого же человека в соседнем") {
    BattleSetup setup = people_in_row(16, 2.0f);
    introduce_squads(setup);
    for (std::size_t i = 0; i < setup.fighters.size(); ++i) {
        const FighterSpec& fighter = setup.fighters[i];
        CAPTURE(fighter.person);
        REQUIRE(fighter.character.buddy.has_value());
        const std::size_t buddy = fighter.character.buddy->value;
        CHECK(buddy / 8 == i / 8);
        CHECK(setup.fighters[buddy].person == fighter.friend_name);
        CHECK(setup.fighters[buddy].character.buddy == FighterId{static_cast<std::uint32_t>(i)});
    }
}

TEST_CASE("друга в бою нет: боец остаётся без друга") {
    BattleSetup setup = people_in_row(3, 2.0f);  // Мастер, Сыч, Кремень без Спички
    introduce_squads(setup);
    CHECK(setup.fighters[0].character.buddy == FighterId{1});
    CHECK_FALSE(setup.fighters[2].character.buddy.has_value());
}

// Правила проверяет tests/state, здесь только то, что цикл передаёт состоянию место бойца.
TEST_CASE("в собранном бою Спичка рядом с Кремнем боится меньше, чем вдали от него") {
    const auto fear = [](float apart_m) {
        BattleSetup setup = people_in_row(4, 0.0f);
        setup.fighters = {setup.fighters[2], setup.fighters[3]};
        setup.fighters[1].pose.position.x += apart_m;
        Threat threat;
        threat.danger = 1.0f;
        threat.confidence = 1.0f;
        setup.fighters[1].knowledge.threats.push_back(threat);
        introduce_squads(setup);
        Parts parts = assemble_parts({setup.map, catalog(), CALLSIGN_DATA_DIR, {}});
        Battle battle(std::move(setup), std::move(parts), catalog(), {});
        battle.run_seconds(5.0);
        return battle.minds()[1].state.fear;
    };
    CHECK(fear(3.0f) < 0.9f * fear(60.0f));
}

// Целая цепочка: увидел, что Малёк лежит, побежал к нему и остался рядом.
TEST_CASE("в собранном бою Якорь добегает к раненому Мальку и остаётся рядом, причина видна") {
    BattleSetup setup = people_in_row(8, 0.0f);
    setup.fighters = {setup.fighters[6], setup.fighters[7]};
    setup.fighters[1].pose.position.x += 20.0f;
    setup.fighters[1].pose.stance = Stance::Prone;
    setup.fighters[1].state.condition = Condition::Incapacitated;
    setup.fighters[0].order = {OrderKind::Hold, setup.fighters[0].pose.position, 5.0f, RiskLimit::Normal};
    introduce_squads(setup);
    Parts parts = assemble_parts({setup.map, catalog(), CALLSIGN_DATA_DIR, {}});
    Battle battle(std::move(setup), std::move(parts), catalog(), {});
    bool named = false;
    for (int i = 0; i < 20 * 20; ++i) {
        battle.step();
        named = named || battle.minds()[0].reason.text.starts_with("Бегу к раненому: ");
    }
    const auto apart = [&] { return length(battle.bodies()[0].pose.position - battle.bodies()[1].pose.position); };
    CHECK(named);
    CHECK(apart() < 3.0f);
    battle.run_seconds(20.0);
    CHECK(apart() < 3.0f);
}
