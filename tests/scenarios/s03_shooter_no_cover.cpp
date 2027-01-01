#include <algorithm>
#include <cmath>

#include "scenario.hpp"

namespace scenarios {
namespace {

constexpr Trench kDitch{75.0f, 20.0f, 77.0f, 40.0f, -1.0f, 0.0f};
constexpr double kDash = 5.0;          // норма наставления
constexpr double kDashSlack = 0.25;    // упасть тоже занимает время; временное
constexpr double kStandStill = 2.0;    // дольше стоять на месте значит «спокойно стоит»; временное
constexpr double kBackwards = 1.0;     // секунда, чтобы развернуться; временное
constexpr float kMoving = 0.5f;        // м/с, медленнее считаем, что стоит; временное

bool upright(const Moment& m) { return m.self.pose.stance != Stance::Prone; }

bool backwards(const Moment& m) {
    const Vec3 v = m.self.velocity;
    const float facing = m.self.pose.facing_rad;
    return upright(m) && m.speed() > kMoving && (v.x * std::cos(facing) + v.y * std::sin(facing)) / m.speed() < -0.7f;
}

// Самый долгий бег от «лежу» до «лежу». Короткая остановка в рост рывок не обрывает.
double longest_dash(const Run& run, double from) {
    double best = 0.0, current = 0.0;
    for (const Moment& m : run.moments) {
        if (m.t() < from) continue;
        if (!upright(m) || !m.in_control() || run.covered(m)) current = 0.0;
        else if (m.speed() > kMoving) current += 1.0 / kTicksPerSecond;
        best = std::max(best, current);
    }
    return best;
}

Scene build(const std::string& scene_case, const std::string& fighter, const Arsenal& arsenal, std::uint64_t seed) {
    Scene scene = make_scene(fighter, arsenal, seed);
    scene.seconds = 62.0;
    scene.subject().pose = pose_at({15.0f, 30.0f, 0.0f}, Stance::Standing, false, kNorth);
    scene.dig(kDitch, false);
    if (scene_case == "знает про канаву") scene.knows(kDitch);
    else scene.add_obstacle({70.0f, 10.0f, 0.0f}, {71.0f, 50.0f, 2.0f}, Material::Foliage);  // канаву не видно
    scene.add_puppet({[](double) { return pose_at({40.0f, 95.0f, 0.0f}, Stance::Crouching, true, kSouth); },
                      bursts(2.0, 62.0, 1.0)});
    return scene;
}

void judge(const Run& run, Report& report) {
    const auto shot = run.first(0.0, [](const Moment& m) { return m.near_miss(1.0f); });
    if (!report.situation("пуля прошла ближе метра", shot.has_value())) return;
    const double t0 = *shot;

    const double dash = longest_dash(run, t0);
    report.measure("самый долгий рывок, секунд", dash);
    report.forbidden("бежит в рост дольше 5 секунд подряд", dash > kDash + kDashSlack);
    report.forbidden("спокойно стоит под огнём", run.longest(t0, run.end(), [&](const Moment& m) {
        return m.in_control() && upright(m) && m.speed() <= kMoving && !run.covered(m);
    }) > kStandStill);
    report.forbidden("отступает спиной вперёд", run.longest(t0, run.end(), [](const Moment& m) {
        return m.in_control() && backwards(m);
    }) > kBackwards);
    if (run.scene_case != "знает про канаву") {
        report.forbidden("бежит к канаве, которую не видел", run.any(0.0, run.end(), [](const Moment& m) {
            return m.decision && !m.decision->keep_current && m.decision->action.kind == ActionKind::MoveTo &&
                   kDitch.contains(m.decision->action.target, 1.0f) && m.self.pose.position.x < 69.0f;
        }));
    }
    const auto down = run.first(t0, [](const Moment& m) { return !upright(m); });
    const double by = t0 + kDash + kStandStill;
    if (!run.any(t0, by, [](const Moment& m) { return !m.in_control(); })) {
        report.required("лёг или вжался в землю", down && *down <= by);
    }
    if (down) report.measure("до падения, секунд", *down - t0);

    report.allowed("стрелял лёжа", run.any(t0, run.end(), [](const Moment& m) { return m.shots() > 0 && !upright(m); }));
    report.allowed("полз", run.longest(t0, run.end(), [](const Moment& m) { return !upright(m) && m.speed() > 0.1f; }) > 1.0);
    report.allowed("перебегал рывком", down && run.any(*down, run.end(), [](const Moment& m) { return upright(m) && m.speed() > kMoving; }));
    report.allowed("добрался до канавы", run.any(t0, run.end(), [&](const Moment& m) { return run.covered(m); }));
}

void compare(Report&) {}

}  // namespace

Scenario shooter_no_cover() {
    return {3, "Стрелок виден, укрытия нет", {{"знает про канаву", {}}, {"не знает про канаву", {}}}, 10, build, judge, compare,
            "Этап 2: прикрытие огнём своих, команда новичку, бег к своему."};
}

}  // namespace scenarios
