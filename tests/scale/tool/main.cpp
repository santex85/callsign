// Замер большого боя: скорость, повторяемость на разном числе потоков, память и размер записи.

#include <unistd.h>

#include <charconv>
#include <cstdlib>
#include <filesystem>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#include "callsign/app/assemble.hpp"
#include "measure.hpp"

namespace {

using namespace callsign;
using namespace callsign::scale;

constexpr const char* usage =
    "callsign_measure [ключи]   один бой, результат таблицами Markdown\n"
    "  --side N          бойцов на сторону, по умолчанию 100\n"
    "  --map open|copies ровное поле или повторённая карта прототипа, по умолчанию open\n"
    "  --light day|night по умолчанию day\n"
    "  --fire steady|volley|none\n"
    "                    steady: все постреливают по расписанию, пули идут рядом; volley: раз в две секунды пуля\n"
    "                    рядом с каждым в один шаг, все сразу ищут укрытие; none: стреляют, только если решили сами.\n"
    "                    По умолчанию steady, а с --losses yes none\n"
    "  --shots N         для steady: выстрелов в минуту на бойца, по умолчанию 30\n"
    "  --losses no|yes   no: попадания никого не выводят из строя, чтобы до конца думали все; по умолчанию no\n"
    "  --squads yes|no   отделения с командиром или каждый сам по приказу, данному до боя; по умолчанию yes\n"
    "  --seconds N       секунд боя, по умолчанию 10\n"
    "  --threads A,B,..  по умолчанию 1,4,8,15\n"
    "  --record yes|no   мерить ли размер записи отдельным прогоном, по умолчанию yes\n"
    "  --keep FILE       то же, но запись оставить в этом файле, например для просмотрщика\n"
    "  --data DIR        папка с числами, по умолчанию data\n";

struct Options {
    BigBattle battle;
    std::vector<unsigned> threads{1, 4, 8, 15};
    bool record = true;
    bool volleys = false;
    bool losses = false;
    bool squads = true;
    std::filesystem::path keep;
    std::filesystem::path data_dir = "data";
};

std::uint32_t number(std::string_view name, std::string_view text) {
    std::uint32_t value = 0;
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
    if (error != std::errc{} || end != text.data() + text.size()) {
        throw std::invalid_argument("плохое значение " + std::string(name) + ": " + std::string(text));
    }
    return value;
}

// Одно из двух слов. Ответ: выбрано ли первое.
bool first_of(std::string_view name, std::string_view text, std::string_view first, std::string_view second) {
    if (text != first && text != second) throw std::invalid_argument("плохое значение " + std::string(name) + ": " + std::string(text));
    return text == first;
}

Options read_options(int argc, char** argv) {
    Options o;
    std::string_view fire;
    for (int i = 1; i < argc; i += 2) {
        const std::string_view name = argv[i];
        if (i + 1 >= argc) throw std::invalid_argument("нет значения у " + std::string(name));
        const std::string_view value = argv[i + 1];
        if (name == "--side") o.battle.per_side = number(name, value);
        else if (name == "--map") o.battle.ground = first_of(name, value, "open", "copies") ? Ground::Open : Ground::Copies;
        else if (name == "--light") o.battle.night = !first_of(name, value, "day", "night");
        else if (name == "--fire") fire = value;
        else if (name == "--losses") o.losses = !first_of(name, value, "no", "yes");
        else if (name == "--squads") o.squads = first_of(name, value, "yes", "no");
        else if (name == "--shots") o.battle.shots_per_minute = number(name, value);
        else if (name == "--seconds") o.battle.seconds = number(name, value);
        else if (name == "--threads") {
            o.threads.clear();
            std::istringstream list{std::string(value)};
            for (std::string item; std::getline(list, item, ',');) o.threads.push_back(number(name, item));
        } else if (name == "--record") o.record = first_of(name, value, "yes", "no");
        else if (name == "--keep") o.keep = argv[i + 1];
        else if (name == "--data") o.data_dir = argv[i + 1];
        else throw std::invalid_argument("неизвестный ключ " + std::string(name));
    }
    if (fire.empty()) fire = o.losses ? "none" : "steady";
    if (fire != "steady" && fire != "volley" && fire != "none") throw std::invalid_argument("плохое значение --fire: " + std::string(fire));
    if (fire == "steady" && o.losses) throw std::invalid_argument("steady с потерями нельзя: по расписанию стреляли бы и выбывшие");
    if (fire != "steady") o.battle.shots_per_minute = 0;
    o.volleys = fire == "volley";
    if (o.battle.seconds < 1.0) throw std::invalid_argument("бой должен длиться хотя бы секунду");
    if (o.threads.empty()) throw std::invalid_argument("не задано ни одного числа потоков");
    return o;
}

// Временный файл записи, убирается и при ошибке.
struct TempRecord {
    TempRecord() {
        std::string name = (std::filesystem::temp_directory_path() / "callsign_measure_XXXXXX").string();
        const int handle = mkstemp(name.data());
        if (handle < 0) throw std::runtime_error("не удалось создать временный файл");
        close(handle);
        path = name;
    }
    ~TempRecord() {
        std::error_code ignored;
        std::filesystem::remove(path, ignored);
    }
    TempRecord(const TempRecord&) = delete;
    TempRecord& operator=(const TempRecord&) = delete;
    std::filesystem::path path;
};

std::string one_digit(double ms) {
    std::ostringstream text;
    text << std::fixed << std::setprecision(1) << ms;
    return text.str();
}

std::string cover_cell(const RunResult& r) {
    if (r.most_cover_searches == 0) return "не искали";
    return std::to_string(r.most_cover_searches) + ", такой шаг до " + one_digit(r.most_cover_step_ms);
}

int run(const Options& o) {
    const Catalog catalog = make_data_loader()->load_catalog(o.data_dir);
    BattleSetup setup = make_big_battle(o.battle, catalog, o.data_dir);
    if (o.squads) form_squads(setup);
    const double seconds = o.battle.seconds;

    std::vector<RunResult> runs;
    for (const unsigned threads : o.threads) runs.push_back(run_battle(setup, catalog, o.data_dir, seconds, {threads, {}, true, o.volleys, o.losses}));
    const double memory_mb = peak_memory_mb();  // до прогона с записью: он занимает больше
    const RunResult& base = runs.front();

    std::cout << std::fixed << std::setprecision(1) << "\n### " << o.battle.per_side << " на " << o.battle.per_side << ", "
              << (o.battle.night ? "ночь" : "день") << ", "
              << (o.battle.ground == Ground::Open ? "ровное поле" : "повторённая карта прототипа") << " "
              << static_cast<int>(setup.map.width_m()) << "×" << static_cast<int>(setup.map.depth_m()) << " м (проверочный бой, не место игры)\n\n"
              << "- Компьютер: " << processor_name() << ", потоков у процессора " << processor_threads() << ".\n"
              << "- Секунд боя: " << static_cast<int>(seconds) << ". Огонь: "
              << (o.volleys ? "пуля рядом с каждым в один шаг, раз в две секунды"
                  : o.battle.shots_per_minute == 0 ? "только по решению бойцов"
                                                : "по расписанию, выстрелов в минуту на бойца " + std::to_string(o.battle.shots_per_minute))
              << ". Потери: " << (o.losses ? "есть" : "выключены, думают все")
              << ". Отделения с командиром: " << (o.squads ? "есть" : "нет") << ".\n- Заглушки: ";
    if (base.stubs.empty()) std::cout << "нет";
    for (std::size_t i = 0; i < base.stubs.size(); ++i) std::cout << (i ? ", " : "") << base.stubs[i];
    std::cout << ".\n- Решений: " << base.decisions << ", пуль рядом с бойцами: " << base.near_misses
              << ", поисков укрытия: " << base.cover_searches << ", угроз на поиск в среднем: " << base.threats_per_search << ".\n"
              << "- Память программы: до " << memory_mb << " МБ.\n\n"
              << "На шаг отведено 50 мс. Все времена в мс на шаг. Первый шаг отдельно, остальное считается со второго."
              << " В первом шаге действия заняли " << base.part_first_ms[static_cast<std::size_t>(Timed::Actions)] << " мс.\n\n"
              << "| Потоков | Первый шаг | В среднем | 99 из 100 не дольше | Самый долгий | В строю в среднем и в конце | Больше всего поисков укрытия за шаг | Бой тот же |\n"
                 "| --- | --- | --- | --- | --- | --- | --- | --- |\n";
    bool same = true;
    for (std::size_t i = 0; i < runs.size(); ++i) {
        const RunResult& r = runs[i];
        const std::size_t differs = first_difference(base, r);
        same = same && differs == 0;
        std::cout << "| " << o.threads[i] << (o.threads[i] > processor_threads() ? " (больше, чем у процессора)" : "") << " | "
                  << r.first_ms << " | " << r.mean_ms << " | " << (r.p99_ms ? one_digit(*r.p99_ms) : "мало шагов") << " | " << r.worst_ms << " (шаг " << r.worst_tick << ") | " << r.mean_active
                  << " и " << r.active_at_end << " из " << setup.fighters.size() << " | " << cover_cell(r) << " | "
                  << (i == 0 ? "с ним сравниваем" : differs == 0 ? "да" : "НЕТ, разошлись на секунде " + std::to_string(differs))
                  << " |\n";
    }

    std::cout << "\nПо частям, в среднем и самый долгий шаг. Все строки, кроме пуль, журнала и остального, это сумма по всем потокам, ждать столько не приходится.\n\n| Часть |";
    for (const unsigned t : o.threads) std::cout << " " << t << " пот. |";
    std::cout << "\n| --- |";
    for (std::size_t i = 0; i < runs.size(); ++i) std::cout << " --- |";
    std::cout << std::setprecision(2);
    for (std::size_t p = 0; p < timed_count; ++p) {
        std::cout << "\n| " << timed_names[p] << " |";
        for (const RunResult& r : runs) std::cout << " " << r.part_mean_ms[p] << " / " << r.part_worst_ms[p] << " |";
    }
    std::cout << "\n| остальное в цикле |";
    for (std::size_t i = 0; i < runs.size(); ++i) {
        if (o.threads[i] != 1) {  // сумма по потокам не вычитается из времени шага
            std::cout << " |";
            continue;
        }
        double rest = runs[i].mean_ms;
        for (const double ms : runs[i].part_mean_ms) rest -= ms;
        std::cout << " " << rest << " |";
    }
    std::cout << "\n\nОтпечаток: " << std::hex << base.digests.back() << std::dec << "\n" << std::setprecision(1);

    if (o.record || !o.keep.empty()) {
        const TempRecord temp;
        const std::filesystem::path file = o.keep.empty() ? temp.path : o.keep;
        const RunResult recorded = run_battle(setup, catalog, o.data_dir, seconds, {o.threads.back(), file, true, o.volleys, o.losses});
        const double mb = static_cast<double>(std::filesystem::file_size(file)) / 1e6;
        const bool unchanged = first_difference(base, recorded) == 0;
        same = same && unchanged;
        const auto journal = static_cast<std::size_t>(Timed::Journal);
        std::cout << "\nЗапись отдельным прогоном: " << mb << " МБ за " << static_cast<int>(seconds) << " с, это "
                  << mb * 60.0 / seconds << " МБ в минуту. Журнал занимает " << recorded.part_mean_ms[journal]
                  << " мс на шаг, самый долгий " << recorded.part_worst_ms[journal] << ". Бой с записью "
                  << (unchanged ? "тот же" : "ДРУГОЙ") << ".\n";
    }
    return same ? 0 : 1;
}

}  // namespace

int main(int argc, char** argv) {
    if (argc == 2 && (std::string_view(argv[1]) == "--help" || std::string_view(argv[1]) == "-h")) {
        std::cout << usage;
        return 0;
    }
    try {
        return run(read_options(argc, argv));
    } catch (const std::invalid_argument& error) {
        std::cerr << error.what() << "\n" << usage;
        return 2;
    } catch (const std::exception& error) {
        std::cerr << error.what() << "\n";
        return 1;
    }
}
