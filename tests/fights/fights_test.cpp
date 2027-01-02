#include <unistd.h>

#include <atomic>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>
#include <vector>

#include "doctest/doctest.h"
#include "fights.hpp"
#include "table.hpp"

using namespace callsign;
using namespace callsign::fights;

namespace {

struct TempFile {
    std::filesystem::path path = std::filesystem::temp_directory_path() / ("callsign-fights-" + std::to_string(getpid()) + ".csv");
    TempFile() { std::filesystem::remove(path); }
    ~TempFile() { std::filesystem::remove(path); }
};

// Двое наших с номерами 0 и 1, двое чужих с номерами 2 и 3.
std::vector<Body> four() {
    std::vector<Body> bodies(4);
    for (std::uint32_t i = 0; i < 4; ++i) {
        bodies[i].id = FighterId{i};
        bodies[i].side = i < 2 ? Side::Ours : Side::Theirs;
    }
    return bodies;
}

Event hit(std::uint32_t who, std::uint32_t whom) { return {FighterId{who}, Hit{.target = FighterId{whom}}}; }

Fight fight_with(std::uint64_t seed, long ours_out, long own_hits = 0) {
    Fight fight;
    fight.seed = seed;
    fight.digest = seed * 1000 + static_cast<std::uint64_t>(ours_out);
    fight[Value::OursOut] = fight[Value::OursHurt] = ours_out;
    fight[Value::OursHitOwn] = own_hits;
    return fight;
}

bool has(const std::string& text, const std::string& part) { return text.find(part) != std::string::npos; }

}  // namespace

TEST_CASE("попадания по своим, раненые и выбывшие считаются порознь") {
    std::vector<Body> bodies = four();
    Tally tally(bodies);
    bodies[1].condition = Condition::Dead;
    bodies[2].condition = Condition::Incapacitated;
    const std::vector<Event> first{{FighterId{0}, ShotFired{}}, hit(0, 1), hit(0, 2), hit(3, 3), {FighterId{0}, SelfAid{.target = FighterId{0}}}};
    tally.see(bodies, first);
    const std::vector<Event> second{hit(0, 1), hit(3, 2), hit(2, 0)};  // первый из них в уже убитого
    tally.see(bodies, second);
    const Fight fight = tally.result();
    CHECK(fight[Value::Shots] == 1);
    CHECK(fight[Value::OursHitOwn] == 1);
    CHECK(fight[Value::TheirsHitOwn] == 1);  // в себя не считается
    CHECK(fight[Value::OursHurt] == 2);
    CHECK(fight[Value::OursOut] == 1);
    CHECK(fight[Value::OursDead] == 1);
    CHECK(fight[Value::TheirsHurt] == 2);
    CHECK(fight[Value::TheirsOut] == 1);
    CHECK(fight[Value::TheirsDead] == 0);
    CHECK(fight[Value::OursBandaged] == 1);
    CHECK_FALSE(tally.over());
}

TEST_CASE("бой кончается, когда стороны не стало, три минуты тихо или прошло 45 минут") {
    std::vector<Body> bodies = four();
    SUBCASE("сторона выбыла") {
        Tally tally(bodies);
        bodies[2].condition = bodies[3].condition = Condition::Dead;
        tally.see(bodies, {});
        CHECK(tally.over());
    }
    SUBCASE("тишина после выстрела") {
        Tally tally(bodies);
        const std::vector<Event> shot{{FighterId{0}, ShotFired{}}};
        for (int i = 0; i < 40; ++i) tally.see(bodies, shot);
        for (int i = 0; i < 3599; ++i) tally.see(bodies, {});
        CHECK_FALSE(tally.over());
        tally.see(bodies, {});
        CHECK(tally.over());
        CHECK(tally.result()[Value::Seconds] == 2);
    }
    SUBCASE("до первого выстрела тишина не в счёт") {
        Tally tally(bodies);
        for (int i = 0; i < 53999; ++i) tally.see(bodies, {});
        CHECK_FALSE(tally.over());
        tally.see(bodies, {});
        CHECK(tally.over());
    }
}

TEST_CASE("готовые бои не считаются заново, оборванная строка считается") {
    const TempFile file;
    std::atomic<int> played = 0;
    const auto play = [&](std::uint64_t seed) {
        ++played;
        return fight_with(seed, static_cast<long>(seed) + 10);
    };
    fill(file.path, 3, 2, play);
    CHECK(played == 3);
    fill(file.path, 5, 2, play);
    CHECK(played == 5);
    fill(file.path, 5, 2, play);
    CHECK(played == 5);
    std::filesystem::resize_file(file.path, std::filesystem::file_size(file.path) - 1);
    CHECK(load(file.path).size() == 4);
    fill(file.path, 5, 2, play);
    CHECK(played == 6);
    const std::vector<Fight> fights = load(file.path);
    REQUIRE(fights.size() == 5);
    for (std::size_t i = 0; i < 5; ++i) {
        CHECK(fights[i].seed == i + 1);
        CHECK(fights[i].digest == fight_with(i + 1, static_cast<long>(i) + 11).digest);
        CHECK(fights[i].values == fight_with(i + 1, static_cast<long>(i) + 11).values);
    }
}

TEST_CASE("сбой в одном бою не теряет готовых и виден снаружи") {
    const TempFile file;
    const auto play = [](std::uint64_t seed) {
        if (seed == 3) throw std::runtime_error("сбой");
        return fight_with(seed, 1);
    };
    CHECK_THROWS_WITH(fill(file.path, 5, 1, play), "сбой");
    CHECK(load(file.path).size() == 2);
}

TEST_CASE("таблица отличает перемену от случая") {
    std::vector<Fight> before, same, worse;
    for (std::uint64_t seed = 1; seed <= 60; ++seed) {
        const long out = static_cast<long>(seed % 5);
        before.push_back(fight_with(seed, out));
        same.push_back(fight_with(seed, static_cast<long>((seed + 2) % 5)));
        worse.push_back(fight_with(seed, out + 2, seed % 2 == 0));
    }
    const std::string unchanged = compare(before, before, 60);
    CHECK(has(unchanged, "Все бои совпали шаг в шаг"));
    CHECK_FALSE(has(unchanged, "| да |"));
    CHECK_FALSE(has(compare(before, same, 60), "| да |"));
    const std::string changed = compare(before, worse, 60);
    // В каждом бою ровно на двоих больше: в разнице случайности нет, хотя сами бои разные.
    CHECK(has(changed, "| Наших выбыло: убиты или тяжело ранены | 2,00 | 4,00 | +2,00 | 0,00 | да |"));
    CHECK(has(changed, "Всего попаданий по своим: у наших было 0, стало 30; у чужих было 0, стало 0."));
    CHECK(has(changed, "Совпали шаг в шаг: 0, совпали по всем числам: 0."));
    CHECK_FALSE(has(changed, "не доказано"));
    std::vector<Fight> remembers_more = before;  // в памяти бойца новое поле, а бой тот же
    for (Fight& fight : remembers_more) ++fight.digest;
    const std::string alike = compare(before, remembers_more, 60);
    CHECK(has(alike, "Совпали шаг в шаг: 0, совпали по всем числам: 60."));
    CHECK(has(alike, "не доказано"));
    // Разницы +2 и -3, по 36 и 24 боя: разброс 2,470, граница 1,96 * 2,470 / sqrt(60) = 0,63.
    CHECK(has(compare(before, same, 60), "| Наших выбыло: убиты или тяжело ранены | 2,00 | 2,00 | +0,00 | 0,63 | нет |"));
    CHECK(has(changed, "| Чужих убито | 0,00 | 0,00 | +0,00 | 0,00 | нет |"));
    CHECK(has(changed, "| Наши попали в своего | 0 | 30 | да |"));
    CHECK_FALSE(has(changed, "это проба"));
    const std::string few = compare(before, worse, 10);
    CHECK(has(few, "Боёв на версию: 10."));
    CHECK(has(few, "это проба"));
    CHECK_THROWS(compare(before, {}, 60));
}

TEST_CASE("критерий Мак-Немара на известных числах") {
    CHECK(chance(0, 0) == doctest::Approx(1.0));
    CHECK(chance(0, 5) == doctest::Approx(2.0 / 32.0));
    CHECK(chance(6, 0) == doctest::Approx(2.0 / 64.0));
    CHECK(chance(1, 9) == doctest::Approx(22.0 / 1024.0));
    CHECK(chance(4, 4) == doctest::Approx(1.0));
}
