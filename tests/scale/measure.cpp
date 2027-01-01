#include "measure.hpp"

#include <sys/resource.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <fstream>
#include <memory>
#include <numeric>
#include <thread>
#include <utility>

#ifdef __APPLE__
#include <sys/sysctl.h>
#endif

#include "callsign/app/assemble.hpp"
#include "callsign/loop/battle.hpp"

namespace callsign::scale {

RunResult run_battle(const BattleSetup& setup, const Catalog& catalog, const std::filesystem::path& data_dir, double seconds,
                     const RunOptions& options) {
    using Time = std::chrono::steady_clock;
    RunResult result;
    PartTimes times;
    Parts parts = assemble_parts({setup.map, catalog, data_dir, options.record_file});
    result.stubs = stub_names(parts);
    if (options.volleys && !setup.fighters.empty()) parts = with_volleys(std::move(parts), setup.fighters.front().loadout.weapon);
    if (!options.losses) parts = without_losses(std::move(parts));
    if (options.part_timers) parts = with_timers(std::move(parts), times);
    LoopSettings settings;
    settings.threads = options.threads;
    Battle battle(setup, std::move(parts), catalog, settings);
    times.take_ms();  // нулевой кадр журнала в шаги не входит

    std::vector<double> steps(static_cast<std::size_t>(std::llround(seconds * settings.ticks_per_second)));
    std::uint64_t threats_seen = 0;
    for (std::size_t i = 0; i < steps.size(); ++i) {
        const auto start = Time::now();
        battle.step();
        steps[i] = std::chrono::duration<double, std::milli>(Time::now() - start).count();

        // Всё ниже в замер шага не входит.
        const auto parts_ms = times.take_ms();
        const std::uint32_t searches = times.take_cover_searches();
        const std::uint64_t threats = times.take_cover_threats();
        result.near_misses += static_cast<std::uint64_t>(std::count_if(
            battle.events().begin(), battle.events().end(), [](const Event& e) { return std::holds_alternative<NearMiss>(e.body); }));
        result.active_at_end = static_cast<std::uint32_t>(std::count_if(
            battle.bodies().begin(), battle.bodies().end(), [](const Body& b) { return b.condition == Condition::Active; }));
        if ((i + 1) % static_cast<std::size_t>(settings.ticks_per_second) == 0 || i + 1 == steps.size()) {
            result.digests.push_back(battle.digest());
        }
        if (i == 0) {
            result.part_first_ms = parts_ms;
            continue;
        }
        const double share = 1.0 / static_cast<double>(steps.size() - 1);
        for (std::size_t p = 0; p < timed_count; ++p) {
            result.part_mean_ms[p] += parts_ms[p] * share;
            result.part_worst_ms[p] = std::max(result.part_worst_ms[p], parts_ms[p]);
        }
        result.mean_active += result.active_at_end * share;
        result.cover_searches += searches;
        threats_seen += threats;
        if (searches > result.most_cover_searches) {
            result.most_cover_searches = searches;
            result.most_cover_step_ms = 0.0;
        }
        if (searches == result.most_cover_searches) result.most_cover_step_ms = std::max(result.most_cover_step_ms, steps[i]);
    }
    battle.finish();

    result.decisions = battle.stats().decisions;
    if (result.cover_searches > 0) {
        result.threats_per_search = static_cast<double>(threats_seen) / static_cast<double>(result.cover_searches);
    }
    if (steps.empty()) return result;
    result.first_ms = steps.front();
    steps.erase(steps.begin());
    if (steps.empty()) return result;
    const auto worst = std::max_element(steps.begin(), steps.end());
    result.worst_ms = *worst;
    result.worst_tick = (worst - steps.begin()) + 2;  // отсчёт с единицы, и первый шаг убран
    result.mean_ms = std::accumulate(steps.begin(), steps.end(), 0.0) / static_cast<double>(steps.size());
    std::sort(steps.begin(), steps.end());
    if (steps.size() >= 199) result.p99_ms = steps[(steps.size() * 99 + 99) / 100 - 1];
    return result;
}

std::size_t first_difference(const RunResult& a, const RunResult& b) {
    const std::size_t common = std::min(a.digests.size(), b.digests.size());
    for (std::size_t i = 0; i < common; ++i) {
        if (a.digests[i] != b.digests[i]) return i + 1;
    }
    return a.digests.size() == b.digests.size() ? 0 : common + 1;
}

std::string processor_name() {
#ifdef __APPLE__
    char name[256] = {};
    std::size_t size = sizeof(name) - 1;
    if (sysctlbyname("machdep.cpu.brand_string", name, &size, nullptr, 0) == 0) return name;
#else
    std::ifstream info("/proc/cpuinfo");
    for (std::string line; std::getline(info, line);) {
        if (line.starts_with("model name")) return line.substr(line.find(':') + 2);
    }
#endif
    return "неизвестный процессор";
}

unsigned processor_threads() { return std::thread::hardware_concurrency(); }

double peak_memory_mb() {
    rusage usage{};
    getrusage(RUSAGE_SELF, &usage);
#ifdef __APPLE__
    return static_cast<double>(usage.ru_maxrss) / 1e6;  // на Mac в байтах
#else
    return static_cast<double>(usage.ru_maxrss) * 1024.0 / 1e6;  // на Linux в килобайтах
#endif
}

}  // namespace callsign::scale
