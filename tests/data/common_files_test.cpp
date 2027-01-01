// Настоящие файлы из data/common.

#include <filesystem>

#include "callsign/data/loader.hpp"
#include "doctest/doctest.h"

using namespace callsign;

namespace {
const std::filesystem::path data_dir = CALLSIGN_DATA_DIR;
}

TEST_CASE("оружие и угрозы прототипа загружаются") {
    const Catalog catalog = make_data()->load_catalog(data_dir);
    CHECK(catalog.weapons.size() == 7);
    CHECK(catalog.threats.size() == 3);
    for (const WeaponType& weapon : catalog.weapons) {
        for (const auto& [name, number] : weapon.numbers.all()) {
            INFO(weapon.name, " ", name);
            CHECK(number.note.find("https://") == 0);
        }
    }
}

TEST_CASE("восемь бойцов прототипа") {
    const auto data = make_data();
    const Catalog catalog = data->load_catalog(data_dir);
    const auto fighters = data->load_fighters(data_dir / "common/fighters.toml", catalog);
    REQUIRE(fighters.size() == 8);
    for (const FighterSpec& fighter : fighters) {
        INFO(fighter.name);
        const Character& c = fighter.character;
        // Сумма черт у всех 18 из 30. В долях это (18 - 6) / 4.
        CHECK(c.composure + c.discipline + c.initiative + c.care + c.observation + c.endurance == 3.0f);
        CHECK(fighter.side == Side::Ours);
        const auto& weapon = catalog.weapons.at(fighter.loadout.weapon.value);
        CHECK(fighter.loadout.rounds_loaded == static_cast<int>(weapon.numbers.at("magazine_rounds").value));
    }
    CHECK(fighters[0].name == "Мастер");
    CHECK(fighters[0].character.composure == 1.0f);
    CHECK(fighters[7].name == "Малёк");
    CHECK(fighters[7].character.composure == 0.0f);
    CHECK(fighters[7].state.experience == 0.0f);
}
