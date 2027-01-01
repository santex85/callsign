// Настоящие файлы из data/common.

#include <algorithm>
#include <filesystem>
#include <string>
#include <vector>

#include "callsign/data/loader.hpp"
#include "doctest/doctest.h"

using namespace callsign;

namespace {
const std::filesystem::path data_dir = CALLSIGN_DATA_DIR;

template <class Item>
bool has(const std::vector<Item>& items, const std::string& name) {
    return std::any_of(items.begin(), items.end(), [&](const Item& item) { return item.name == name; });
}
}

TEST_CASE("оружие и угрозы прототипа загружаются") {
    const Catalog catalog = make_data()->load_catalog(data_dir);
    // По именам, а не по числу: новая запись не должна ломать проверку.
    for (const char* name : {"АК-74", "РПК-74", "ПКМ", "СВД", "РГД-5", "Ф-1", "82-мм миномёт"}) CHECK_MESSAGE(has(catalog.weapons, name), name);
    for (const char* name : {"Стрелок", "Мины и артиллерия", "Растяжка или мина на земле"}) CHECK_MESSAGE(has(catalog.threats, name), name);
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

TEST_CASE("осветительная мина: есть все числа, которые нужны циклу") {
    const Catalog catalog = make_data()->load_catalog(data_dir);
    REQUIRE_FALSE(catalog.flares.empty());
    for (const FlareType& flare : catalog.flares) {
        INFO(flare.name);
        for (const char* name : {"burn_time_s", "descent_mps", "intensity_cd", "burst_height_m"}) {
            CHECK(flare.numbers.at(name).value > 0.0);
        }
    }
}
