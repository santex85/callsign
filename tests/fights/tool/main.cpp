// Полные бои 8 на 12: посчитать в файл или сравнить два файла. Обычно зовут через tests/fights/compare.sh.

#include <cstdio>
#include <exception>
#include <filesystem>
#include <stdexcept>
#include <string>

#include "fights.hpp"
#include "table.hpp"

int main(int argc, char** argv) try {
    using namespace callsign::fights;
    const std::string what = argc > 1 ? argv[1] : "";
    const auto count = [&](int i) {
        const long value = std::stol(argv[i]);
        if (value < 1) throw std::invalid_argument("чисел меньше одного здесь не бывает");
        return static_cast<std::uint64_t>(value);
    };
    if (what == "play" && argc == 7) {
        const std::filesystem::path data_dir = argv[2];
        const std::string squads = argv[6];
        if (squads != "yes" && squads != "no") throw std::invalid_argument("отделения: yes или no");
        fill(argv[3], count(4), static_cast<unsigned>(count(5)), [&](std::uint64_t seed) { return play(seed, data_dir, squads == "yes"); },
             [](std::uint64_t done, std::uint64_t all) {
                 std::fprintf(stderr, "готово боёв %llu из %llu\n", static_cast<unsigned long long>(done), static_cast<unsigned long long>(all));
             });
        return 0;
    }
    if (what == "compare" && argc == 5) {
        std::fputs(compare(load(argv[2]), load(argv[3]), count(4)).c_str(), stdout);
        return 0;
    }
    std::fprintf(stderr,
                 "callsign_fights play ПАПКА_DATA ФАЙЛ СКОЛЬКО ПОТОКОВ ОТДЕЛЕНИЯ   досчитать бои с номерами от 1, готовые не трогает; отделения yes или no\n"
                 "callsign_fights compare ДО ПОСЛЕ СКОЛЬКО                         таблица «до и после»\n");
    return 2;
} catch (const std::exception& error) {
    std::fprintf(stderr, "%s\n", error.what());
    return 1;
}
