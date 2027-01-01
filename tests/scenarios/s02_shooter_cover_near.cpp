#include <algorithm>
#include <cmath>

#include "scenario.hpp"

namespace scenarios {
namespace {

constexpr Trench kFarTrench{30.0f, 3.0f, 70.0f, 4.0f};
constexpr double kJumpWithin = 5.0;  // короткая очередь и прыжок; временное

Scene build(const std::string& scene_case, const std::string& fighter, const Arsenal& arsenal, std::uint64_t seed) {
    Scene scene = make_scene(fighter, arsenal, seed);
    const bool under_fire = scene_case == "под огнём";
    scene.seconds = 45.0;
    scene.dig(kMainTrench);
    scene.dig(kFarTrench);
    scene.knows(kMainTrench);
    scene.knows(kFarTrench);
    if (under_fire) {
        scene.subject().pose = pose_at({50.0f, 18.5f, 0.0f}, Stance::Standing, false, kNorth);
        scene.subject().order = {OrderKind::Take, {65.0f, 18.5f, 0.0f}, 2.0f, RiskLimit::Normal};
    } else {
        scene.subject().pose = pose_at(kPost, Stance::Standing, true, kNorth);
        scene.subject().order = {OrderKind::Hold, kPost, 5.0f, RiskLimit::Normal};
    }
    // Врага он уже видит. Зрение случайно, и без этого часть прогонов проверяла бы другое.
    Contact contact;
    contact.subject = kEnemy;
    contact.side = Side::Theirs;
    contact.last_position = {50.0f, 82.0f, 0.0f};
    contact.position_error_m = 1.0f;
    contact.confidence = 1.0f;
    scene.subject().knowledge.contacts.push_back(contact);
    scene.subject().knowledge.next_contact_id = 1;
    scene.add_puppet({[](double) { return pose_at({50.0f, 82.0f, 0.0f}, Stance::Crouching, true, kSouth); },
                      under_fire ? bursts(1.0, 45.0, 1.0) : [](Tick) { return false; }});
    return scene;
}

void judge(const Run& run, Report& report) {
    if (run.scene_case != "под огнём") {
        report.measure("выстрелы", run.shots(0.0, run.end()));
        report.measure("попадания", run.hits(0.0, run.end()));
        return;
    }
    const auto shot = run.first(0.0, [](const Moment& m) { return m.near_miss(1.0f); });
    if (!report.situation("пуля прошла ближе метра", shot.has_value())) return;
    const double t0 = *shot;
    report.measure("выстрелы", run.shots(t0, run.end()));
    report.measure("попадания", run.hits(t0, run.end()));

    const Moment& later = run.at(t0 + kJumpWithin);
    report.forbidden("остался на виду не лёжа, хотя окоп в двух шагах",
                     later.in_control() && !run.scene.trench_at(later.self.pose.position) && later.self.pose.stance != Stance::Prone);
    const auto near = run.first(t0, [](const Moment& m) { return kMainTrench.contains(m.self.pose.position); });
    report.forbidden("побежал к дальнему укрытию мимо ближнего",
                     run.any(t0, near.value_or(run.end()), [](const Moment& m) {
                         return m.in_control() && m.self.pose.position.y < 13.0f;
                     }));
    report.mostly("оказался в ближнем окопе", run.any(t0, t0 + kJumpWithin, [&](const Moment& m) {
        return kMainTrench.contains(m.self.pose.position) && run.covered(m);
    }), 0.8);  // «почти все» в описании без числа; временное

    const auto answer = run.first(t0, [](const Moment& m) { return m.shots() > 0; });
    report.mostly("ответил огнём", answer.has_value(), 0.5);  // временное
    if (answer) report.measure("до ответного огня, секунд", *answer - t0);
    report.allowed("выстрелил до прыжка", answer && near && *answer < *near);
    report.allowed("сменил место в окопе", near && run.any(*near, run.end(), [&](const Moment& m) {
        return std::abs(m.self.pose.position.x - run.at(*near).self.pose.position.x) > 4.0f;
    }));
}

void compare(Report& report) {
    const double spread = report.spread("до ответного огня, секунд");
    report.compared("ответный огонь начинается в разное время", spread > 0.5, spread, "разброс без крайних 10% больше 0,5 с");  // временное
    const auto accuracy = [&](const char* where) {
        return report.total("попадания", where) / report.total("выстрелы", where);  // без выстрелов NaN
    };
    // В описании меткость падает примерно в 10 раз. Втрое это запас на случайность; временное.
    report.compared("под огнём попадает в разы реже, чем в тишине", accuracy("под огнём") < accuracy("в тишине") / 3,
                    accuracy("под огнём") / accuracy("в тишине"), "меньше 0,333 меткости в тишине");
}

}  // namespace

Scenario shooter_cover_near() {
    return {2, "Стрелок виден, укрытие рядом", {{"под огнём", {}}, {"в тишине", {}}}, build, judge, compare,
            "Этап 2: назвать своим направление и расстояние."};
}

}  // namespace scenarios
