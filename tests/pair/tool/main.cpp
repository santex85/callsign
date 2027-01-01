#include <cstdio>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <string>

#include "pair.hpp"

// Записывает по одному бою каждой пары и печатает, чем они отличаются в среднем по многим боям.
namespace {

using namespace pair;

void print(const Duo& duo, int battles) {
    const Comparison result = compare(duo, battles);
    std::printf("\n%s и %s%s: распорядок в среднем разный на %.0f%%, внутри одного боя на %.0f%%\n", duo.names[0].c_str(), duo.names[1].c_str(),
                duo.same_experience ? ", опыт одинаковый" : "", 100.0 * result.difference(), 100.0 * result.within_battle);
    const auto row = [&](const char* what, auto value) {
        std::printf("  %8.2f %8.2f  %s\n", value(result.people[0]), value(result.people[1]), what);
    };
    const auto argument = [](Argument a) {
        return [a](const Habits& h) { return h.shoot_arguments[static_cast<std::size_t>(a)]; };
    };
    row("на виду под огнём, с", [](const Habits& h) { return h.exposed_under_fire_s; });
    row("после огня ждал, прежде чем выглянуть, с", [](const Habits& h) { return h.hidden_after_s; });
    row("на виду после огня, с", [](const Habits& h) { return h.exposed_after_s; });
    row("выстрелов с начала обстрела", [](const Habits& h) { return h.shots; });
    row("подавление после огня, 0..1", [](const Habits& h) { return h.suppression_after; });
    row("страх после огня, 0..1", [](const Habits& h) { return h.fear_after; });
    std::printf("  почему стреляет или нет после огня, средний вес довода:\n");
    row("опасность", argument(Argument::Threat));
    row("состояние", argument(Argument::State));
    row("характер", argument(Argument::Character));
    row("что знает о враге", argument(Argument::Knowledge));
    row("патроны", argument(Argument::Supplies));
    row("укрытие", argument(Argument::Cover));
}

}  // namespace

int main(int argc, char** argv) try {
    if (argc < 2 || argc > 3) {
        std::fprintf(stderr, "callsign_pair_record ПАПКА [СКОЛЬКО_БОЁВ], по умолчанию 80\n");
        return 2;
    }
    const std::filesystem::path folder = argv[1];
    const int battles = argc > 2 ? std::atoi(argv[2]) : 80;
    if (battles < 1) throw std::invalid_argument("число боёв должно быть больше нуля");
    std::filesystem::create_directories(folder);
    play({{"Мастер", "Малёк"}}, 1, folder / "master-i-malyok.battle");
    play({{"Кремень", "Лис"}}, 1, folder / "kremen-i-lis.battle");

    std::printf("В среднем по %d боям\n", battles);
    for (const bool same : {false, true}) {
        print({{"Мастер", "Малёк"}, same}, battles);
        print({{"Кремень", "Лис"}, same}, battles);
    }
    std::printf("\nДля сравнения двойники: разница только от случая\n");
    for (const char* name : {"Мастер", "Малёк", "Кремень", "Лис"}) {
        const Comparison twins = compare({{name, name}}, battles);
        std::printf("  %s: в среднем %.0f%%, внутри одного боя %.0f%%\n", name, 100.0 * twins.difference(), 100.0 * twins.within_battle);
    }
} catch (const std::exception& error) {
    std::fprintf(stderr, "%s\n", error.what());
    return 1;
}
