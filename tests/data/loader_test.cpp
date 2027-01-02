#include "callsign/data/loader.hpp"

#include <cmath>
#include <string>

#include "doctest/doctest.h"
#include "temp_dir.hpp"

using namespace callsign;
namespace fs = std::filesystem;

namespace {

template <class Load>
void check_error(const fs::path& file, int line, const std::string& part_of_message, Load load) {
    INFO("ждём в строке ", line, ": ", part_of_message);
    try {
        load();
        FAIL_CHECK("ошибки нет");
    } catch (const DataError& error) {
        const std::string message = error.what();
        INFO("получили: ", message);
        CHECK(error.file() == file);
        CHECK(error.line() == line);
        CHECK(message.find(file.string() + ":" + std::to_string(line)) == 0);
        CHECK(message.find(part_of_message) != std::string::npos);
    }
}

void check_numbers_error(const std::string& text, int line, const std::string& part_of_message) {
    const TempDir dir;
    const fs::path file = dir.write("numbers.toml", text);
    check_error(file, line, part_of_message, [&] { make_data()->load_parameters(file); });
}

// Строка с числом идёт четвёртой.
void check_number_error(const std::string& number, const std::string& part_of_message) {
    check_numbers_error("[sources]\nbook = \"https://example.org\"\n[numbers]\nx = " + number + "\n", 4, part_of_message);
}

const std::string weapons = R"([[weapon]]
name = "Автомат"
kind = "small_arm"
[weapon.numbers]
speed_mps = { value = 900, min = 800, max = 1000, provisional = "пример" }
[[weapon]]
name = "Граната"
kind = "grenade"
)";

const std::string threats = R"([[threat]]
name = "Стрелок"
saved_by = ["parapet", "smoke"]
can_respond = "yes"
)";

std::string replaced(std::string text, const std::string& from, const std::string& to) {
    const auto at = text.find(from);
    REQUIRE(at != std::string::npos);
    return text.replace(at, from.size(), to);
}

std::string shape(const std::string& stance, const std::string& exposed) {
    return "[[shape]]\nstance = \"" + stance + "\"\nexposed = " + exposed +
           "\neye_m = 0.5\nmuzzle_m = 0.4\ntop_m = 0.6\nhalf_width_m = 0.2\nhalf_length_m = 0.3\n";  // 8 строк
}

const std::string body_marks = R"([marks]
eye_m = { min = 0, max = 2, provisional = "пример" }
muzzle_m = { min = 0, max = 2, provisional = "пример" }
top_m = { min = 0, max = 2, provisional = "пример" }
half_width_m = { min = 0, max = 2, provisional = "пример" }
half_length_m = { min = 0, max = 2, provisional = "пример" }
)";  // 6 строк

const std::string flares = "[[flare]]\nname = \"Факел\"\n[flare.numbers]\n"
                           "burn_time_s = { value = 30, min = 20, max = 40, provisional = \"пример\" }\n";

const std::string body = body_marks + shape("standing", "false") + shape("standing", "true") +
                         shape("crouching", "false") + shape("crouching", "true") + shape("prone", "false") +
                         shape("prone", "true");

Catalog small_catalog() {
    Catalog catalog;
    catalog.weapons = {{"Граната", WeaponKind::Grenade, {}}, {"Автомат", WeaponKind::SmallArm, {}}};
    return catalog;
}

const std::string fighter_marks = R"([marks]
composure = { min = 1, max = 5, design = "черта" }
discipline = { min = 1, max = 5, design = "черта" }
initiative = { min = 1, max = 5, design = "черта" }
care = { min = 1, max = 5, design = "черта" }
observation = { min = 1, max = 5, design = "черта" }
endurance = { min = 1, max = 9, design = "черта" }
experience = { min = 0, max = 1, provisional = "пример" }
stress = { min = 0, max = 1, provisional = "пример" }
trust_in_commander = { min = 0, max = 1, provisional = "пример" }
fatigue = { min = 0, max = 1, provisional = "пример" }
hours_awake = { min = 0, max = 100, provisional = "пример" }
rounds_loaded = { min = 0, max = 30, provisional = "пример" }
rounds_spare = { min = 0, max = 300, provisional = "пример" }
grenades = { min = 0, max = 5, provisional = "пример" }
bandages = { min = 0, max = 5, provisional = "пример" }
)";  // 16 строк

const std::string fighter = R"([[fighter]]
name = "Первый"
side = "theirs"
weapon = "Автомат"
rounds_loaded = 30
rounds_spare = 120
grenade = "Граната"
grenades = 2
bandages = 1
composure = 1
discipline = 2
initiative = 3
care = 4
observation = 5
endurance = 3
experience = 0.25
stress = 0.5
trust_in_commander = 0.75
fatigue = 0.1
hours_awake = 20
)";

void check_fighter_error(const std::string& text, int line, const std::string& part_of_message) {
    const TempDir dir;
    const fs::path file = dir.write("fighters.toml", text);
    check_error(file, line, part_of_message, [&] { make_data()->load_fighters(file, small_catalog()); });
}

const std::string map_head = R"(size_m = [50, 25]
base_height_m = 1
[marks]
size_m = { min = 25, max = 9000, design = "пример" }
base_height_m = { min = 0, max = 1, design = "пример" }
from_m = { min = -50, max = 50, design = "пример" }
to_m = { min = -50, max = 50, design = "пример" }
width_m = { min = 0, max = 10, design = "пример" }
height_m = { min = -5, max = 5, design = "пример" }
slope_m = { min = 0, max = 10, design = "пример" }
min_m = { min = -5, max = 50, design = "пример" }
max_m = { min = -5, max = 50, design = "пример" }
)";  // 12 строк

MapDesc read_map(const std::string& text) {
    const TempDir dir;
    return make_data()->load_map(dir.write("map.toml", text));
}

void check_map_error(const std::string& text, int line, const std::string& part_of_message) {
    const TempDir dir;
    const fs::path file = dir.write("map.toml", text);
    check_error(file, line, part_of_message, [&] { make_data()->load_map(file); });
}

// Высота клетки, в которую попала точка.
float height(const MapDesc& map, double x, double y) {
    const int column = static_cast<int>(std::floor(x / 0.25));
    const int row = static_cast<int>(std::floor(y / 0.25));
    const MapTile& tile = map.tiles[static_cast<std::size_t>(row / 100 * map.tiles_x + column / 100)];
    return tile.heights[static_cast<std::size_t>(row % 100 * 100 + column % 100)];
}

}  // namespace

TEST_CASE("число: три вида пометок, диапазон и ссылка доходят до кода") {
    const TempDir dir;
    const auto table = make_data()->load_parameters(dir.write("numbers.toml", R"(
[sources]
book = "https://example.org/book"
test = "https://example.org/test"
[numbers]
a_m = { value = 1.5, min = 1, max = 3, source = "book", comment = "с. 12" }
b_m = { value = 2, min = 2, max = 2, source = ["book", "test"] }
c_s = { value = -1, min = -2, max = 0, provisional = "догадка" }
d = { value = 3, min = 1, max = 5, design = "шкала" }
)"));
    REQUIRE(table.all().size() == 4);
    CHECK(table.at("a_m").value == 1.5);
    CHECK(table.at("a_m").min == 1.0);
    CHECK(table.at("a_m").max == 3.0);
    CHECK(table.at("a_m").provenance == Provenance::Source);
    CHECK(table.at("a_m").note == "https://example.org/book; с. 12");
    CHECK(table.at("b_m").note == "https://example.org/book, https://example.org/test");
    CHECK(table.at("c_s").provenance == Provenance::Provisional);
    CHECK(table.at("c_s").note == "догадка");
    CHECK(table.at("d").provenance == Provenance::DesignDecision);
}

TEST_CASE("число без пометки или диапазона не загружается") {
    check_number_error("5", "нет диапазона и пометки");
    check_number_error("{ value = 5, min = 1, max = 9 }", "ровно одна пометка");
    check_number_error("{ value = 5, min = 1, max = 9, source = \"book\", design = \"да\" }", "ровно одна пометка");
    check_number_error("{ value = 5, min = 1, max = 9, provisional = \" \" }", "пустая строка");
    check_number_error("{ value = 5, min = 1, max = 9, provisional = true }", "нужна строка");
    check_number_error("{ value = 5, min = 1, max = 9, source = \"bok\" }", "источника bok нет");
    check_number_error("{ value = 5, min = 1, max = 9, source = [] }", "пустой список");
    check_number_error("{ value = 5, max = 9, source = \"book\" }", "нет поля min");
    check_number_error("{ value = 5, min = 1, source = \"book\" }", "нет поля max");
    check_number_error("{ min = 1, max = 9, source = \"book\" }", "нет поля value");
}

TEST_CASE("плохое число не загружается") {
    check_number_error("{ value = 10, min = 1, max = 9, source = \"book\" }", "вне диапазона");
    check_number_error("{ value = 0, min = 1, max = 9, source = \"book\" }", "вне диапазона");
    check_number_error("{ value = 5, min = 9, max = 1, source = \"book\" }", "min больше max");
    check_number_error("{ value = nan, min = 1, max = 9, source = \"book\" }", "конечным");
    check_number_error("{ value = 5, min = 1, max = inf, source = \"book\" }", "конечным");
    check_number_error("{ value = \"5\", min = 1, max = 9, source = \"book\" }", "нужно число");
    check_number_error("{ value = 5, min = 1, max = 9, source = \"book\", coment = \"\" }", "незнакомое поле coment");
}

TEST_CASE("ошибки файла называют строку") {
    check_numbers_error("[numbers]\n\nx = { value = \n", 3, "ошибка в записи TOML");
    check_numbers_error("[numbers]\nx = { value = 1, min = 1, max = 1, design = \"а\" }\nx = 2\n", 3, "ошибка в записи TOML");
    check_numbers_error("[numbers]\n\n[number]\n", 3, "незнакомое поле number");
    check_numbers_error("[sources]\na = \"\"\n", 2, "пустая строка");

    const TempDir dir;
    const fs::path missing = dir.path() / "missing.toml";
    check_error(missing, 0, "не читается", [&] { make_data()->load_parameters(missing); });
    check_error(dir.path(), 0, "не читается", [&] { make_data()->load_parameters(dir.path()); });
}

TEST_CASE("каталог: номера из common, остальные части добавляют числа") {
    const TempDir dir;
    dir.write("common/weapons.toml", weapons);
    dir.write("common/threats.toml", threats);
    dir.write("common/body.toml", body);
    dir.write("common/flares.toml", flares);
    dir.write("ballistics/weapons.toml", R"([[weapon]]
name = "Граната"
[weapon.numbers]
radius_m = { value = 5, min = 1, max = 9, provisional = "пример" }
)");
    dir.write("state/weapons.toml", R"([[weapon]]
name = "Автомат"
[weapon.numbers]
fear = { value = 1, min = 0, max = 1, design = "пример" }
)");
    dir.write("knowledge/threats.toml", R"([[threat]]
name = "Стрелок"
[threat.numbers]
danger = { value = 1, min = 0, max = 1, design = "пример" }
)");
    const Catalog catalog = make_data()->load_catalog(dir.path());
    REQUIRE(catalog.weapons.size() == 2);
    CHECK(catalog.weapons[0].name == "Автомат");
    CHECK(catalog.weapons[0].kind == WeaponKind::SmallArm);
    CHECK(catalog.weapons[0].numbers.at("speed_mps").value == 900.0);
    CHECK(catalog.weapons[0].numbers.contains("fear"));
    CHECK(catalog.weapons[1].kind == WeaponKind::Grenade);
    CHECK(catalog.weapons[1].numbers.at("radius_m").value == 5.0);
    REQUIRE(catalog.threats.size() == 1);
    CHECK(catalog.threats[0].saved_by == std::vector{Protection::Parapet, Protection::Smoke});
    CHECK(catalog.threats[0].can_respond == CanRespond::Yes);
    CHECK(catalog.threats[0].numbers.contains("danger"));
    REQUIRE(catalog.flares.size() == 1);
    CHECK(catalog.flares[0].name == "Факел");
    CHECK(catalog.flares[0].numbers.at("burn_time_s").value == 30.0);
}

TEST_CASE("каталог: ошибки") {
    const TempDir dir;
    const fs::path common = dir.write("common/weapons.toml", weapons);
    const fs::path threat_file = dir.write("common/threats.toml", threats);
    const auto load = [&] { make_data()->load_catalog(dir.path()); };

    dir.write("common/weapons.toml", weapons + "[[weapon]]\nname = \"Автомат\"\nkind = \"small_arm\"\n");
    check_error(common, 9, "уже есть", load);
    dir.write("common/weapons.toml", "[[weapon]]\nname = \"А\"\nkind = \"laser\"\n");
    check_error(common, 3, "незнакомое слово laser", load);
    dir.write("common/weapons.toml", "[[weapon]]\nname = \"А\"\n");
    check_error(common, 1, "нет поля kind", load);
    dir.write("common/weapons.toml", "");
    check_error(common, 1, "нет ни одной записи [[weapon]]", load);
    dir.write("common/weapons.toml", "[weapon]\nname = \"А\"\n");
    check_error(common, 1, "нужен список записей", load);
    dir.write("common/weapons.toml", weapons);

    dir.write("common/threats.toml", "[[threat]]\nname = \"А\"\ncan_respond = \"no\"\nsaved_by = [\n\"trench\",\n\"luck\"]\n");
    check_error(threat_file, 6, "незнакомое слово luck", load);
    dir.write("common/threats.toml", threats);

    const std::string number = " = { value = 1, min = 0, max = 1, design = \"пример\" }\n";
    const fs::path part = dir.write("state/weapons.toml", "[[weapon]]\nname = \"Автомат\"\n[weapon.numbers]\nspeed_mps" + number);
    check_error(part, 4, "уже задано", load);
    dir.write("state/weapons.toml", "[[weapon]]\nname = \"Пушка\"\n");
    check_error(part, 1, "нет в common", load);
    dir.write("state/weapons.toml", "[[weapon]]\nname = \"Автомат\"\n[weapon.numbers]\nfear = 1\n");
    check_error(part, 4, "нет диапазона и пометки", load);
    dir.write("state/weapons.toml", "[[weapon]]\nname = \"Автомат\"\n[weapon.numbers]\nfear = { value = 1, min = 0, max = 1 }\n");
    check_error(part, 4, "ровно одна пометка", load);
    fs::remove(part);

    fs::remove(common);
    check_error(common, 0, "не читается", load);
    check_error(dir.path() / "нет", 0, "не читается", [&] { make_data()->load_catalog(dir.path() / "нет"); });
}

TEST_CASE("размеры тела: читаются для каждой позы") {
    const TempDir dir;
    dir.write("common/weapons.toml", weapons);
    dir.write("common/threats.toml", threats);
    dir.write("common/body.toml", replaced(body, "\"prone\"\nexposed = true\neye_m = 0.5", "\"prone\"\nexposed = true\neye_m = 0.55"));
    dir.write("common/flares.toml", flares);
    const BodyShapes shapes = make_data()->load_catalog(dir.path()).body;
    CHECK(shapes.at(Stance::Prone, true).eye_m == 0.55f);
    const BodyShape& other = shapes.at(Stance::Standing, false);
    CHECK(other.eye_m == 0.5f);
    CHECK(other.muzzle_m == 0.4f);
    CHECK(other.top_m == 0.6f);
    CHECK(other.half_width_m == 0.2f);
    CHECK(other.half_length_m == 0.3f);
}

TEST_CASE("размеры тела: ошибки") {
    const TempDir dir;
    dir.write("common/weapons.toml", weapons);
    dir.write("common/threats.toml", threats);
    const fs::path file = dir.path() / "common" / "body.toml";
    const auto check = [&](const std::string& text, int line, const std::string& message) {
        dir.write("common/body.toml", text);
        check_error(file, line, message, [&] { make_data()->load_catalog(dir.path()); });
    };
    check_error(file, 0, "не читается", [&] { make_data()->load_catalog(dir.path()); });
    check(replaced(body, "top_m = { min = 0, max = 2, provisional = \"пример\" }", ""), 12, "top_m: у числа нет диапазона и пометки");
    check(replaced(body, "max = 2, provisional = \"пример\"", "max = 2"), 2, "ровно одна пометка");
    check(body_marks + shape("standing", "true"), 1, "нет размеров для позы standing, exposed = false");
    check(body + shape("prone", "true"), 55, "уже заданы");
    check(replaced(body, "muzzle_m = 0.4", "muzzle_m = 0.5"), 7, "muzzle_m < eye_m");
    check(replaced(body, "top_m = 0.6", "top_m = 0.5"), 7, "eye_m < top_m");
    check(replaced(body, "half_width_m = 0.2", "half_width_m = 0"), 13, "код принимает только");
    check(replaced(body, "exposed = false", "exposed = 0"), 9, "true или false");
    check(replaced(body, "\"crouching\"", "\"sitting\""), 24, "незнакомое слово sitting");
}

TEST_CASE("осветительная мина: число без пометки и лишнее поле не загружаются") {
    const TempDir dir;
    dir.write("common/weapons.toml", weapons);
    dir.write("common/threats.toml", threats);
    dir.write("common/body.toml", body);
    const auto load = [&] { make_data()->load_catalog(dir.path()); };
    check_error(dir.write("common/flares.toml", replaced(flares, ", provisional = \"пример\"", "")), 4, "ровно одна пометка", load);
    check_error(dir.write("common/flares.toml", "[[flare]]\nname = \"Факел\"\nkind = \"mortar\"\n"), 3, "незнакомое поле kind", load);
}

TEST_CASE("бойцы: черты, снаряжение и состояние") {
    const TempDir dir;
    const auto fighters =
        make_data()->load_fighters(dir.write("fighters.toml", fighter_marks + fighter), small_catalog());
    REQUIRE(fighters.size() == 1);
    const FighterSpec& first = fighters[0];
    CHECK(first.name == "Первый");
    CHECK(first.side == Side::Theirs);
    CHECK(first.loadout.weapon == WeaponId{1});
    CHECK(first.loadout.grenade == WeaponId{0});
    CHECK(first.loadout.rounds_loaded == 30);
    CHECK(first.loadout.rounds_spare == 120);
    CHECK(first.loadout.grenades == 2);
    CHECK(first.loadout.bandages == 1);
    CHECK(first.character.composure == 0.0f);
    CHECK(first.character.discipline == 0.25f);
    CHECK(first.character.initiative == 0.5f);
    CHECK(first.character.care == 0.75f);
    CHECK(first.character.observation == 1.0f);
    CHECK(first.character.endurance == 0.5f);
    CHECK(first.state.experience == 0.25f);
    CHECK(first.state.stress == 0.5f);
    CHECK(first.state.trust_in_commander == 0.75f);
    CHECK(first.state.fatigue == 0.1f);
    CHECK(first.state.hours_awake == 20.0f);
}

TEST_CASE("бойцы: ошибки") {
    const std::string good = fighter_marks + fighter;
    check_fighter_error(replaced(good, "stress = { min = 0, max = 1, provisional = \"пример\" }\n", "\n"), 33,
                        "stress: у числа нет диапазона и пометки");
    check_fighter_error(replaced(good, "stress = { min = 0, max = 1, provisional = \"пример\" }",
                                 "stress = { min = 0, max = 1 }"), 9, "ровно одна пометка");
    check_fighter_error(fighter, 5, "нет диапазона и пометки");
    check_fighter_error(replaced(good, "composure = 1", "composure = 6"), 26, "вне диапазона");
    check_fighter_error(replaced(good, "endurance = 3", "endurance = 7"), 31, "код принимает только от 1 до 5");
    check_fighter_error(replaced(good, "care = 4\n", ""), 17, "нет поля care");
    check_fighter_error(replaced(good, "care = 4", "kindness = 4"), 29, "незнакомое поле kindness");
    check_fighter_error(replaced(good, "bandages = 1", "bandages = 1.5"), 25, "целое");
    check_fighter_error(replaced(good, "\"Автомат\"", "\"Пушка\""), 20, "нет оружия Пушка");
    check_fighter_error(replaced(good, "\"Автомат\"", "\"Граната\""), 20, "не подходит");
    check_fighter_error(replaced(good, "grenade = \"Граната\"\n", ""), 17, "нет поля grenade");
    check_fighter_error(replaced(good, "[marks]\n", "[marks]\nkomposure = { min = 1, max = 5, design = \"черта\" }\n"), 2,
                        "незнакомое поле komposure");
    check_fighter_error(fighter_marks, 1, "нет ни одной записи [[fighter]]");
    check_fighter_error("fighter = []\n", 1, "нет ни одной записи [[fighter]]");
    check_fighter_error(good + fighter, 37, "такой боец уже есть");
}

TEST_CASE("бойцы: друг и личный страх") {
    const TempDir dir;
    const auto load = [&](const std::string& text) { return make_data()->load_fighters(dir.write("fighters.toml", fighter_marks + text), small_catalog()); };
    const auto with = [](const std::string& name, const std::string& lines) {
        return replaced(fighter, "name = \"Первый\"\n", "name = \"" + name + "\"\n" + lines);
    };
    const auto pair = load(with("Первый", "friend = \"Второй\"\npersonal_fear = \"close_blast\"\n") + with("Второй", ""));
    CHECK(pair[0].person == "Первый");
    CHECK(pair[0].friend_name == "Второй");
    CHECK(pair[0].character.personal_fear == PersonalFear::CloseBlast);
    CHECK(pair[1].friend_name.empty());
    CHECK(pair[1].character.personal_fear == PersonalFear::None);
    CHECK_FALSE(pair[0].character.buddy.has_value());  // кто это в бою, решает расстановка

    const std::string good = fighter_marks + fighter;
    const std::string name = "name = \"Первый\"\n";
    check_fighter_error(replaced(good, name, name + "friend = \"Никто\"\n"), 19, "нет бойца Никто");
    check_fighter_error(replaced(good, name, name + "friend = \"Первый\"\n"), 19, "самому себе");
    check_fighter_error(replaced(good, name, name + "personal_fear = \"spiders\"\n"), 19, "незнакомое слово spiders");
}

TEST_CASE("карта: полоса, склон и порядок") {
    const MapDesc map = read_map(map_head + R"(
[[strip]] # бруствер
from_m = [10, 10]
to_m = [40, 10]
width_m = 3
height_m = 1.5
slope_m = 0
[[strip]] # окоп поверх него
from_m = [10, 10]
to_m = [40, 10]
width_m = 1
height_m = -0.5
slope_m = 0
[[strip]] # лощина: дно шириной 2 м, склоны по 4 м
from_m = [20, 20]
to_m = [30, 20]
width_m = 2
height_m = -1
slope_m = 4
)");
    CHECK(map.tiles_x == 2);
    CHECK(map.tiles_y == 1);
    CHECK(height(map, 1, 1) == 1.0f);
    // Полоса идёт через границу участков (x = 25).
    for (const double x : {11.0, 24.9, 25.1, 39.0}) {
        CHECK(height(map, x, 10.1) == -0.5f);
        CHECK(height(map, x, 9.6) == -0.5f);
        CHECK(height(map, x, 11.1) == 1.5f);
        CHECK(height(map, x, 8.6) == 1.5f);
        CHECK(height(map, x, 11.6) == 1.0f);
    }
    // Конец полосы круглый.
    CHECK(height(map, 8.6, 10.1) == 1.5f);
    CHECK(height(map, 8.6, 11.4) == 1.0f);

    CHECK(height(map, 25, 20.1) == -1.0f);
    // Центр клетки на y = 22.125: от края дна 1.125 м из 4, высота 1 - 2 * (1 - 1.125 / 4).
    CHECK(height(map, 25, 22.1) == doctest::Approx(-0.4375));
    CHECK(height(map, 25, 24.9) == doctest::Approx(0.9375));
}

TEST_CASE("карта: препятствия") {
    const MapDesc map = read_map(map_head + "[[obstacle]]\nmin_m = [1, 2, 0]\nmax_m = [3, 4, 1.5]\nmaterial = \"brick\"\n");
    REQUIRE(map.obstacles.size() == 1);
    CHECK(map.obstacles[0].min == Vec3{1.0f, 2.0f, 0.0f});
    CHECK(map.obstacles[0].max == Vec3{3.0f, 4.0f, 1.5f});
    CHECK(map.obstacles[0].material == Material::Brick);
}

TEST_CASE("карта: ошибки") {
    check_map_error(replaced(map_head, "[50, 25]", "[50, 30]"), 1, "делиться на участки");
    check_map_error(replaced(map_head, "[50, 25]", "[50, 5000]"), 1, "код принимает только");
    check_map_error(replaced(map_head, "[50, 25]", "[50]"), 1, "нужен список");
    check_map_error(replaced(map_head, "base_height_m = 1\n", "\n"), 1, "нет поля base_height_m");
    check_map_error(replaced(map_head, "size_m = { min = 25, max = 9000, design = \"пример\" }", ""), 1,
                    "нет диапазона и пометки");
    const std::string strip = "[[strip]]\nfrom_m = [1, 1]\nto_m = [2, 2]\nwidth_m = 1\nheight_m = 1\nslope_m = 0\n";
    check_map_error(map_head + replaced(strip, "width_m = 1", "width_m = 0.1"), 16, "код принимает только");
    check_map_error(map_head + replaced(strip, "slope_m = 0\n", ""), 13, "нет поля slope_m");
    const std::string box = "[[obstacle]]\nmin_m = [1, 2, 0]\nmax_m = [3, 2, 1]\nmaterial = \"brick\"\n";
    check_map_error(map_head + box, 13, "меньше max_m");
    const std::string outside = "[[obstacle]]\nmin_m = [1, 25, 0]\nmax_m = [3, 26, 1]\nmaterial = \"brick\"\n";
    check_map_error(map_head + replaced(box, "[3, 2, 1]", "[3, 4, 1]") + outside, 17, "за краем карты");
    check_map_error(map_head + replaced(replaced(strip, "[1, 1]", "[1, -9]"), "[2, 2]", "[2, -9]"), 13, "за краем карты");
    // Пометка, которой никто не пользуется, тоже проверяется.
    check_map_error(replaced(map_head, "slope_m = { min = 0, max = 10", "slope_m = { min = 20, max = 10"), 10, "min больше max");
}
