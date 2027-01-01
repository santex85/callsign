// Запуск боя без графики: печатает отпечаток и время расчёта.

#include <algorithm>
#include <charconv>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <string>
#include <string_view>

#include "callsign/app/assemble.hpp"
#include "callsign/loop/battle.hpp"

namespace {

struct Options {
    std::uint32_t ours = 8;
    std::uint32_t theirs = 8;
    std::uint32_t seconds = 60;
    std::uint32_t threads = 1;
    std::uint64_t seed = 1;
    std::filesystem::path data_dir = "data";
    std::filesystem::path record_file;
};

constexpr const char* usage =
    "callsign_battle [--ours N] [--theirs N] [--seconds N] [--threads N] [--seed N] [--data DIR] [--record FILE]\n"
    "  --threads 0  взять столько потоков, сколько есть у процессора\n"
    "  --record     записать бой в файл; пока журнал заглушка, файл не появится\n";

template <class Number>
Number parse(std::string_view name, std::string_view text) {
    Number value{};
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
    if (error != std::errc{} || end != text.data() + text.size()) {
        throw std::invalid_argument("плохое значение " + std::string(name) + ": " + std::string(text));
    }
    return value;
}

Options read_options(int argc, char** argv) {
    Options options;
    for (int i = 1; i < argc; i += 2) {
        const std::string_view name = argv[i];
        if (i + 1 >= argc) throw std::invalid_argument("нет значения у " + std::string(name));
        const std::string_view value = argv[i + 1];
        if (name == "--ours") options.ours = parse<std::uint32_t>(name, value);
        else if (name == "--theirs") options.theirs = parse<std::uint32_t>(name, value);
        else if (name == "--seconds") options.seconds = parse<std::uint32_t>(name, value);
        else if (name == "--threads") options.threads = parse<std::uint32_t>(name, value);
        else if (name == "--seed") options.seed = parse<std::uint64_t>(name, value);
        else if (name == "--data") options.data_dir = argv[i + 1];
        else if (name == "--record") options.record_file = argv[i + 1];
        else throw std::invalid_argument("неизвестный ключ " + std::string(name));
    }
    return options;
}

int run(const Options& options) {
    using Time = std::chrono::steady_clock;
    callsign::BattleSetup setup = callsign::make_empty_battle(options.ours, options.theirs, options.seed);
    const callsign::Catalog catalog = callsign::make_data_loader()->load_catalog(options.data_dir);
    callsign::Parts parts = callsign::assemble_parts({setup.map, catalog, options.data_dir, options.record_file});
    callsign::LoopSettings settings;
    settings.threads = options.threads;
    callsign::Battle battle(std::move(setup), std::move(parts), catalog, settings);

    const std::int64_t ticks = std::int64_t{options.seconds} * settings.ticks_per_second;
    double total_ms = 0.0;
    double worst_ms = 0.0;
    for (std::int64_t i = 0; i < ticks; ++i) {
        const auto start = Time::now();
        battle.step();
        const double ms = std::chrono::duration<double, std::milli>(Time::now() - start).count();
        total_ms += ms;
        worst_ms = std::max(worst_ms, ms);
    }
    battle.finish();

    std::cout << "бойцов: " << battle.bodies().size() << ", потоков: " << battle.threads()
              << ", секунд боя: " << options.seconds << ", решений: " << battle.stats().decisions << "\n"
              << "расчёт: " << total_ms << " мс, шаг в среднем " << (ticks > 0 ? total_ms / static_cast<double>(ticks) : 0.0)
              << " мс, самый долгий " << worst_ms << " мс, на шаг отведено " << 1000.0 / settings.ticks_per_second << " мс\n"
              << "отпечаток: " << std::hex << battle.digest() << "\n";
    return 0;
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
