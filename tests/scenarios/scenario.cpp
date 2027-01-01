#include "scenario.hpp"

#include <algorithm>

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

std::array<Scenario, 10> all_scenarios() {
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
    report.required("срыв случается редко", report.mean("доля сорвавшихся") < scenario.breakdowns_below);
    for (const SceneCase& each : scenario.cases) {
        if (!each.apart) continue;
        report.required("срыв случается редко: " + each.name,
                        report.mean("доля сорвавшихся, отдельно", each.name) < scenario.breakdowns_below);
    }
    scenario.compare(report);
}

Report run_scenario(const Scenario& scenario, const Catalog& catalog, const PartsFactory& make_parts, int repeats) {
    const Arsenal arsenal = find_arsenal(catalog);
    Report report;
    for_each_run(scenario, repeats > 0 ? repeats : scenario.repeats,
                 [&](const std::string& scene_case, const std::string& fighter, std::uint64_t seed) {
                     Run run = play(scenario.build(scene_case, fighter, arsenal, seed), catalog, make_parts);
                     run.scene_case = scene_case;
                     run.fighter = fighter;
                     judge_run(scenario, run, report);
                 });
    finish_report(scenario, report);
    return report;
}

}  // namespace scenarios
