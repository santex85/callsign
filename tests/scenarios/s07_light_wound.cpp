#include <algorithm>

#include "scenario.hpp"

namespace scenarios {
namespace {

constexpr Tick kHitTick = 200;
constexpr double kHit = 10.0;
constexpr double kFireEnds = 120.0;
constexpr const char* kWounded = "ранен";

Scene build(const std::string& scene_case, const std::string& fighter, const Arsenal& arsenal, std::uint64_t seed) {
    Scene scene = make_scene(fighter, arsenal, seed);
    scene.seconds = 240.0;
    scene.dig(kMainTrench);
    scene.knows(kMainTrench);
    scene.subject().pose = pose_at(kPost, Stance::Standing, true, kNorth);
    scene.subject().order = {OrderKind::Hold, kPost, 5.0f, RiskLimit::Normal};
    scene.add_puppet({[](double) { return pose_at({50.0f, 80.0f, 0.0f}, Stance::Crouching, true, kSouth); },
                      bursts(2.0, kFireEnds, 4.0)});
    if (scene_case == kWounded) {
        const Wound scratch{BodyRegion::Arm, 0.15f, 0.15f};  // рука работает, кровь идёт несильно; временные числа
        scene.injected.push_back({kHitTick, Hit{kSubject, arsenal.mortar, {0.0f, -1.0f, 0.0f}, scratch}});
    }
    return scene;
}

void judge(const Run& run, Report& report) {
    const auto treated = run.first(kHit, [](const Moment& m) {
        return std::any_of(m.events.begin(), m.events.end(), [](const Event& e) {
            const auto* aid = std::get_if<SelfAid>(&e.body);
            return aid && aid->target == kSubject;
        });
    });
    // Меткость сравниваем, пока рана не обработана и враг стреляет.
    const double untreated = std::min(treated.value_or(kFireEnds), kFireEnds);
    report.measure("выстрелы", run.shots(kHit, untreated));
    report.measure("попадания", run.hits(kHit, untreated));
    if (run.scene_case != kWounded) return;

    const auto wounded = run.first(kHit, [](const Moment& m) { return !m.mind.state.wounds.empty(); });
    if (!report.situation("рана появилась", wounded && *wounded < kHit + 1.0)) return;

    report.forbidden("перевязывается на виду под огнём", run.any(kHit, kFireEnds, [&](const Moment& m) {
        return m.in_control() && m.under_way(ActionKind::BandageSelf) && !run.covered(m);
    }));
    report.forbidden("выбыл от царапины", run.any(kHit, run.end(), [](const Moment& m) {
        return m.self.condition != Condition::Active;
    }));
    report.forbidden("без сильного испуга лежит без движения", run.longest(kHit, kFireEnds, [](const Moment& m) {
        const bool idle = m.mind.activity.phase != ActionPhase::Running || m.under_way(ActionKind::Wait);
        return m.mind.state.fear_stage == FearStage::Composed && m.self.pose.stance == Stance::Prone && idle;
    }) >= 30.0);  // временное
    report.mostly("продолжает бой", run.shots(*wounded, kHit + 60.0) > 0, 0.5);  // «большинство» за минуту; временное
    report.mostly("перевязался в укрытии", treated && run.covered(run.at(*treated)), 0.5);  // временное
    report.allowed("перевязался ещё под огнём, в укрытии", treated && *treated < kFireEnds && run.covered(run.at(*treated)));
    if (treated) report.measure("до перевязки, секунд", *treated - kHit);
}

void compare(Report& report) {
    const auto accuracy = [&](const char* where) { return report.total("попадания", where) / report.total("выстрелы", where); };
    report.compared("необработанная рана мешает стрелять", accuracy(kWounded) < 0.9 * accuracy("цел"),
                    accuracy(kWounded) / accuracy("цел"), "меньше 0,9 меткости целого");  // запас временный
}

}  // namespace

Scenario light_wound() {
    return {7, "Лёгкое ранение", {{kWounded, {}}, {"цел", {}}}, build, judge, compare,
            "Этап 2: позвать медика или друга, доложить о ране или промолчать."};
}

}  // namespace scenarios
