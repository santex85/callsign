#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "report.hpp"
#include "run.hpp"

namespace scenarios {

// Условия, в которых играется сценарий. Пустой список бойцов: все восемь.
struct SceneCase {
    std::string name;
    std::vector<std::string> fighters;
    bool apart = false;  // срывы здесь считаются отдельно и не разбавляют долю по остальным условиям
};

// Прогонов на каждого бойца в каждых условиях. При 10 хороший боец мог не пройти по невезению.
inline constexpr int kRepeats = 80;

// «Хоть кто-то так поступает»: один случай на сотни прогонов ещё ничего не показывает.
inline constexpr double kSomeone = 0.05;

struct Scenario {
    int number = 0;
    std::string title;
    std::vector<SceneCase> cases;
    Scene (*build)(const std::string& scene_case, const std::string& fighter, const Arsenal& arsenal, std::uint64_t seed) = nullptr;
    void (*judge)(const Run& run, Report& report) = nullptr;  // один прогон
    void (*compare)(Report& report) = nullptr;                // все прогоны вместе
    std::string not_checked;  // что из описания здесь не проверяется и почему
    // «Редко» в описании без числа. Срыв снимает запреты, поэтому граница строгая; временное.
    double breakdowns_below = 0.15;
};

Scenario bullet_from_nowhere();   // 1
Scenario shooter_cover_near();    // 2
Scenario shooter_no_cover();      // 3
Scenario mortar_shelling();       // 4
Scenario enemy_lost();            // 5
Scenario ammo_running_out();      // 6
Scenario light_wound();           // 7
Scenario order_to_hold();         // 8
Scenario second_night_awake();    // 9
Scenario grenade_range();         // 10
std::vector<Scenario> all_scenarios();

// Судит один прогон: общие правила и правила сценария.
void judge_run(const Scenario& scenario, const Run& run, Report& report);
void finish_report(const Scenario& scenario, Report& report);

// Играет прогоны всех сценариев вперемешку в нескольких потоках (0: сколько есть у процессора).
// Отчёты собираются по порядку и от числа потоков не зависят.
std::vector<Report> run_scenarios(const std::vector<Scenario>& scenarios, const Catalog& catalog, const PartsFactory& make_parts,
                                  int repeats = kRepeats, unsigned threads = 0);

// Случайность у каждого бойца своя, иначе восемь прогонов с одним зерном похожи. В разных условиях зерно бойца то же:
// так их можно сравнивать между собой.
std::uint64_t seed_of(const std::string& fighter, int repeat);

// Обходит все прогоны сценария: условия, боец, зерно.
template <class Visit>
void for_each_run(const Scenario& scenario, int repeats, Visit&& visit) {
    for (const SceneCase& each : scenario.cases) {
        for (const std::string& fighter : each.fighters.empty() ? fighter_names() : each.fighters) {
            for (int i = 1; i <= repeats; ++i) visit(each.name, fighter, seed_of(fighter, i));
        }
    }
}

// Окоп, в котором начинается большинство сценариев.
inline constexpr Trench kMainTrench{30.0f, 20.0f, 70.0f, 21.0f};
inline constexpr Vec3 kPost{50.0f, 20.5f, -1.1f};

}  // namespace scenarios
