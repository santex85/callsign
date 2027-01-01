#include <algorithm>
#include <filesystem>
#include <random>
#include <string>
#include <system_error>
#include <utility>

#include "callsign/journal/journal.hpp"
#include "doctest/doctest.h"
#include "pair.hpp"

using namespace pair;

namespace {

constexpr int kBattles = 16;

// Двойники отличаются только случаем. Разные люди должны отличаться сильнее, чем любые из двойников.
void check_stands_out(Duo duo) {
    const double different = compare(duo, kBattles).difference();
    for (const std::string& name : duo.names) {
        const double twins = compare({{name, name}, duo.same_experience}, kBattles).difference();
        INFO(duo.names[0], " и ", duo.names[1], ": ", different, ", двойники ", name, ": ", twins);
        CHECK(twins > 0.0);  // ноль значил бы, что двойников сравнили с ними же
        CHECK(different > twins);
    }
}

double weight(const Habits& habits, Argument argument) { return habits.shoot_arguments[static_cast<std::size_t>(argument)]; }

struct TempFolder {
    TempFolder() {
        std::random_device random;
        do {
            path = std::filesystem::temp_directory_path() / ("callsign_pair_" + std::to_string(random()));
        } while (!std::filesystem::create_directory(path));
    }
    ~TempFolder() {
        std::error_code ignored;
        std::filesystem::remove_all(path, ignored);
    }
    TempFolder(const TempFolder&) = delete;
    TempFolder& operator=(const TempFolder&) = delete;
    std::filesystem::path path;
};

}  // namespace

TEST_CASE("обстрел у обоих один и тот же, и от самих бойцов он не зависит") {
    const Outcome first = play({{"Мастер", "Малёк"}}, 1);
    const Outcome second = play({{"Лис", "Кремень"}}, 2);
    REQUIRE(first.incoming[0].size() == 90);  // 30 секунд по очереди из трёх пуль
    CHECK(first.incoming[0] == first.incoming[1]);
    CHECK(first.incoming == second.incoming);
    for (const Outcome* outcome : {&first, &second}) {
        const auto first_miss = [](const std::vector<Look>& looks) {
            return std::find_if(looks.begin(), looks.end(), [](const Look& l) { return l.near_misses > 0; }) - looks.begin();
        };
        CHECK(first_miss(outcome->people[0]) == first_miss(outcome->people[1]));
        CHECK(first_miss(outcome->people[0]) < static_cast<std::ptrdiff_t>(outcome->people[0].size()));
    }
}

TEST_CASE("разные бойцы под одним обстрелом ведут себя по-разному") {
    check_stands_out({{"Мастер", "Малёк"}});
    check_stands_out({{"Кремень", "Лис"}});
}

TEST_CASE("и с одинаковым опытом разные: дело в человеке, а не в опыте") {
    check_stands_out({{"Мастер", "Малёк"}, true});
    check_stands_out({{"Кремень", "Лис"}, true});
}

// Только направление. Насколько сильной должна быть разница, нигде не решено.
TEST_CASE("по доводам видно, почему они разные") {
    const Comparison nerves = compare({{"Мастер", "Малёк"}}, kBattles);
    INFO("состояние: ", weight(nerves.people[0], Argument::State), " и ", weight(nerves.people[1], Argument::State));
    CHECK(weight(nerves.people[0], Argument::State) > weight(nerves.people[1], Argument::State));
    const Comparison habits = compare({{"Кремень", "Лис"}}, kBattles);
    INFO("характер: ", weight(habits.people[0], Argument::Character), " и ", weight(habits.people[1], Argument::Character));
    CHECK(weight(habits.people[0], Argument::Character) < 0.0);
    CHECK(weight(habits.people[1], Argument::Character) > 0.0);
}

TEST_CASE("в записи есть весь бой, и каждое решение объяснено") {
    const TempFolder folder;
    const std::filesystem::path file = folder.path / "pair.battle";
    const Duo duo{{"Мастер", "Малёк"}};
    const Outcome recorded = play(duo, 1, file);
    CHECK(recorded.digest == play(duo, 1).digest);
    const auto record = callsign::open_record(file);
    CHECK(record->state() == callsign::RecordState::Complete);
    CHECK(record->frame_count() == recorded.people[0].size() + 1);
    CHECK(record->setup().fighters[0].name == "Мастер");
    CHECK(record->setup().fighters[1].name == "Малёк");
    CHECK(callsign::unexplained_decisions(*record).empty());
}
