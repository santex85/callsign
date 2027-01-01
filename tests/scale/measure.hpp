#pragma once

#include <array>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

#include "big_battle.hpp"
#include "timed_parts.hpp"

namespace callsign::scale {

struct RunOptions {
    unsigned threads = 1;
    std::filesystem::path record_file;  // пусто: не писать. Запись и замер скорости делать разными прогонами
    bool part_timers = true;
    bool volleys = false;  // см. with_volleys
    bool losses = false;  // false: попадания никого не выводят из строя, см. without_losses
};

// Первый шаг отдельно: в нём все решают сразу и ищут дальний путь, дальше такого не бывает.
// Средние, самые долгие и числа о поиске укрытий считаются со второго шага.
struct RunResult {
    double first_ms = 0.0;
    std::array<double, timed_count> part_first_ms{};
    double mean_ms = 0.0;  // на шаг
    std::optional<double> p99_ms;  // 99 шагов из 100 не дольше. Пусто: шагов меньше, чем в 10 секундах боя, это был бы просто самый долгий
    double worst_ms = 0.0;
    std::int64_t worst_tick = 0;
    std::array<double, timed_count> part_mean_ms{};
    std::array<double, timed_count> part_worst_ms{};
    std::vector<std::uint64_t> digests;  // отпечаток в конце каждой секунды боя, последний в конце боя
    std::uint64_t decisions = 0;
    std::uint64_t near_misses = 0;
    double mean_active = 0.0;  // сколько бойцов в строю, в среднем за шаг
    std::uint32_t active_at_end = 0;
    std::uint64_t cover_searches = 0;
    double threats_per_search = 0.0;  // от скольких угроз сразу ищут укрытие, в среднем
    std::uint32_t most_cover_searches = 0;  // больше всего поисков укрытия за один шаг
    double most_cover_step_ms = 0.0;        // самый долгий шаг из тех, где их столько
    std::vector<std::string> stubs;
};

RunResult run_battle(const BattleSetup& setup, const Catalog& catalog, const std::filesystem::path& data_dir, double seconds,
                     const RunOptions& options);

// На какой секунде бои разошлись, 0: не разошлись.
std::size_t first_difference(const RunResult& a, const RunResult& b);

std::string processor_name();
unsigned processor_threads();
double peak_memory_mb();  // больше всего памяти, что программа занимала с запуска

}  // namespace callsign::scale
