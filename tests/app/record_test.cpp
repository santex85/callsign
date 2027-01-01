#include <filesystem>
#include <random>
#include <string>
#include <utility>

#include "callsign/app/assemble.hpp"
#include "callsign/loop/battle.hpp"
#include "doctest/doctest.h"

using namespace callsign;

// Содержимое записи проверяют в tests/journal, здесь только то, что журнал подключён к бою.
TEST_CASE("бой собранный из частей пишется в названный файл") {
    std::random_device random;
    std::filesystem::path folder;
    do {
        folder = std::filesystem::temp_directory_path() / ("callsign_app_" + std::to_string(random()));
    } while (!std::filesystem::create_directory(folder));
    const std::filesystem::path file = folder / "battle";

    const auto run = [](const std::filesystem::path& record_file) {
        BattleSetup setup = make_empty_battle(2, 2, 1);
        const Catalog catalog = make_data_loader()->load_catalog(CALLSIGN_DATA_DIR);
        Parts parts = assemble_parts({setup.map, catalog, CALLSIGN_DATA_DIR, record_file});
        Battle battle(std::move(setup), std::move(parts), catalog, {});
        battle.run_seconds(1.0);
        battle.finish();
        return battle.digest();
    };
    const auto without = run({});
    CHECK(std::filesystem::is_empty(folder));
    const auto with = run(file);
    CHECK(std::filesystem::exists(file));
    CHECK(with == without);  // запись на ход боя не влияет

    std::filesystem::remove_all(folder);
}
