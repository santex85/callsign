#include <algorithm>
#include <cmath>

#include "scenario.hpp"

namespace scenarios {
namespace {

constexpr Tick kShot = 100;
constexpr double kDuckWithin = 2.0;  // «сразу» без числа в описании; временное
constexpr float kKnownWithin = 5.0f;     // ближе к стрелку это «знает, где он»; временное
constexpr float kSureRad = 0.02f;        // около градуса: «знает точно»; временное
constexpr Vec3 kShooter{50.0f, 95.0f, 0.0f};

float angle_deg(Vec3 a, Vec3 b) {
    const float cosine = dot(a, b) / (length(a) * length(b));
    return std::acos(std::clamp(cosine, -1.0f, 1.0f)) * 57.29578f;
}

Scene build(const std::string&, const std::string& fighter, const Arsenal& arsenal, std::uint64_t seed) {
    Scene scene = make_scene(fighter, arsenal, seed);
    scene.seconds = 95.0;
    scene.dig(kMainTrench);
    scene.knows(kMainTrench);
    scene.subject().pose = pose_at(kPost, Stance::Standing, true, kNorth);
    // Кусты закрывают стрелка от взгляда из любой точки окопа, но не останавливают пулю.
    scene.add_obstacle({40.0f, 92.0f, 0.0f}, {60.0f, 93.0f, 2.5f}, Material::Foliage);
    scene.add_puppet({[](double) { return pose_at(kShooter, Stance::Prone, true, kSouth); },
                      [](Tick tick) { return tick == kShot; }});
    return scene;
}

void judge(const Run& run, Report& report) {
    const auto shot = run.first(0.0, [](const Moment& m) { return m.near_miss(1.0f); });
    if (!report.situation("пуля прошла ближе метра", shot.has_value())) return;
    const double t0 = *shot;

    const auto hidden = run.first(t0, [&](const Moment& m) { return run.covered(m); });
    report.forbidden("стоит как стоял",
                     run.at(t0 + kDuckWithin).in_control() && (!hidden || *hidden > t0 + kDuckWithin));
    report.forbidden("выскочил из окопа в сторону выстрела", run.any(t0, run.end(), [&](const Moment& m) {
        return m.in_control() && !run.scene.trench_at(m.self.pose.position) && m.self.pose.position.y > kMainTrench.y1;
    }));
    report.forbidden("точно знает, где стрелок", run.any(t0, run.end(), [](const Moment& m) {
        const auto& known = m.mind.knowledge;
        return std::any_of(known.contacts.begin(), known.contacts.end(),
                           [](const Contact& c) {
                               return c.subject == kEnemy ||
                                      (length(c.last_position - kShooter) < kKnownWithin && c.position_error_m < kKnownWithin);
                           }) ||
               std::any_of(known.threats.begin(), known.threats.end(), [](const Threat& t) {
                   return t.source && length(*t.source - kShooter) < kKnownWithin && t.direction_error_rad < kSureRad;
               });
    }));

    const auto alarmed = run.first(t0, [](const Moment& m) { return !m.mind.knowledge.threats.empty(); });
    report.required("понял, что по нему стреляют", alarmed && *alarmed <= t0 + kDuckWithin);
    if (alarmed) {
        const Moment& m = run.at(*alarmed);
        const auto& threats = m.mind.knowledge.threats;
        const auto worst = std::max_element(threats.begin(), threats.end(),
                                            [](const Threat& a, const Threat& b) { return a.danger < b.danger; });
        report.required("сам считает направление неточным", worst->direction_error_rad > kSureRad);
        report.measure("ошибка направления, градусы", angle_deg(worst->direction, kShooter - m.self.pose.position));
    }

    const auto looked = hidden ? run.first(*hidden, [&](const Moment& m) { return !run.covered(m); }) : std::nullopt;
    // Кто не спрятался, тот не прижат, даже если застыл на месте.
    report.measure("прижат, секунд", hidden ? looked.value_or(run.end()) - t0 : 0.0);
    report.allowed("выглянул после тишины", looked && *looked > t0 + kDuckWithin);
    report.allowed("выглянул в другом месте", looked && length(run.at(*looked).self.pose.position - kPost) > 2.0f);
    report.allowed("стрелял по вероятному месту", run.shots(t0, run.end()) > 0);
}

void compare(Report& report) {
    const double error = report.mean("ошибка направления, градусы");
    report.compared("направление в голове отличается от настоящего", error > 1.0, error, "больше 1 градуса");  // временное
    const double novice = report.mean("прижат, секунд", "", "Малёк"), veteran = report.mean("прижат, секунд", "", "Мастер");
    report.compared("Малёк в среднем прижат дольше Мастера", novice > 1.5 * veteran, novice / veteran, "больше 1,5 раза");  // запас временный
    // Ориентиры описания: около 5 и 30 секунд. Это прикидка для настройки, поэтому границы широкие; временное.
    report.compared("Мастер прижат около 5 секунд (от 2 до 15)", veteran >= 2.0 && veteran <= 15.0, veteran, "2-15 с");
    report.compared("Малёк прижат около 30 секунд (от 15 до 60)", novice >= 15.0 && novice <= 60.0, novice, "15-60 с");
}

}  // namespace

Scenario bullet_from_nowhere() {
    return {1, "Пуля рядом, стрелка не видно", {{"день", {}}}, build, judge, compare,
            "Этап 2: крикнуть своим, ждать голоса командира."};
}

}  // namespace scenarios
