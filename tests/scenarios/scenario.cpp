#include "scenario.hpp"

#include <algorithm>
#include <numeric>
#include <random>
#include <sstream>

#include "callsign/loop/workers.hpp"

namespace scenarios {
namespace {

bool mentions_state(const Reason& reason) {
    return std::any_of(reason.arguments.begin(), reason.arguments.end(),
                       [](const WeighedArgument& a) { return a.argument == Argument::State; });
}

// Правила, общие для всех сценариев.
void judge_common(const Run& run, bool apart, Report& report) {
    bool silent = false, unexplained_break = false, broke = false;
    for (const Moment& m : run.moments) {
        const bool apathetic = m.mind.state.fear_stage == FearStage::Apathetic;
        broke = broke || apathetic;
        if (!m.decision) continue;
        silent = silent || m.decision->reason.text.empty();
        unexplained_break = unexplained_break || (apathetic && !mentions_state(m.decision->reason));
    }
    report.forbidden("поступок без короткой причины", silent);
    report.forbidden("сорвался, а состояния среди причин нет", unexplained_break);
    report.measure(apart ? "доля сорвавшихся, отдельно" : "доля сорвавшихся", broke ? 1.0 : 0.0);
}

}  // namespace

std::vector<Scenario> all_scenarios() {
    return {bullet_from_nowhere(), shooter_cover_near(), shooter_no_cover(), mortar_shelling(),    enemy_lost(),
            ammo_running_out(),    light_wound(),        order_to_hold(),    second_night_awake(), grenade_range()};
}

void judge_run(const Scenario& scenario, const Run& run, Report& report) {
    report.begin_run(run.scene_case, run.fighter, run.seed);
    const std::string& missing = run.scene.arsenal.missing;
    report.situation("оружие сценария есть в каталоге", missing.empty());
    const bool apart = std::any_of(scenario.cases.begin(), scenario.cases.end(),
                                   [&](const SceneCase& c) { return c.apart && c.name == run.scene_case; });
    judge_common(run, apart, report);
    scenario.judge(run, report);
}

void finish_report(const Scenario& scenario, Report& report) {
    report.end_runs();
    std::ostringstream limit;
    limit << "меньше " << scenario.breakdowns_below;
    const auto rare = [&](const std::string& text, double share) {
        report.compared(text, share < scenario.breakdowns_below, share, limit.str());
    };
    rare("срыв случается редко", report.mean("доля сорвавшихся"));
    for (const SceneCase& each : scenario.cases) {
        if (!each.apart) continue;
        rare("срыв случается редко: " + each.name, report.mean("доля сорвавшихся, отдельно", each.name));
    }
    scenario.compare(report);
}

std::uint64_t seed_of(const std::string& fighter, int repeat) {
    const auto& names = fighter_names();
    const auto index = std::find(names.begin(), names.end(), fighter) - names.begin();
    return static_cast<std::uint64_t>(index) * 1000 + static_cast<std::uint64_t>(repeat);
}

std::vector<Report> run_scenarios(const std::vector<Scenario>& scenarios, const Catalog& catalog, const PartsFactory& make_parts,
                                  int repeats, unsigned threads) {
    struct Job {
        std::size_t scenario;
        std::string scene_case, fighter;
        std::uint64_t seed;
    };
    std::vector<Job> jobs;
    for (std::size_t i = 0; i < scenarios.size(); ++i) {
        for_each_run(scenarios[i], repeats, [&](const std::string& scene_case, const std::string& fighter, std::uint64_t seed) {
            jobs.push_back({i, scene_case, fighter, seed});
        });
    }
    // Потоки берут работу подряд идущими кусками, а прогоны сценариев 6, 8 и 10 в десятки раз длиннее прочих.
    // Поэтому раздаём вперемешку. На отчёт порядок не влияет.
    std::vector<std::size_t> order(jobs.size());
    std::iota(order.begin(), order.end(), std::size_t{0});
    std::shuffle(order.begin(), order.end(), std::mt19937{1});

    const Arsenal arsenal = find_arsenal(catalog);
    std::vector<Report> parts(jobs.size());
    Workers(threads).for_each(jobs.size(), [&](std::size_t n) {
        const Job& job = jobs[order[n]];
        const Scenario& scenario = scenarios[job.scenario];
        Run run = play(scenario.build(job.scene_case, job.fighter, arsenal, job.seed), catalog, make_parts);
        run.scene_case = job.scene_case;
        run.fighter = job.fighter;
        judge_run(scenario, run, parts[order[n]]);
    });

    std::vector<Report> reports(scenarios.size());
    for (std::size_t n = 0; n < jobs.size(); ++n) reports[jobs[n].scenario].absorb(parts[n]);
    for (std::size_t i = 0; i < scenarios.size(); ++i) finish_report(scenarios[i], reports[i]);
    return reports;
}

}  // namespace scenarios
