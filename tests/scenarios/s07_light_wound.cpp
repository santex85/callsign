#include <algorithm>
#include <cmath>
#include <optional>

#include "scenario.hpp"

namespace scenarios {
namespace {

constexpr Tick kHitTick = 200;
constexpr double kHit = 10.0;
constexpr double kFireEnds = 120.0;
// Держит прижатым одна пуля каждые 2-5 секунд, подавляет пуля в 1-3 метрах (Сторр). Взяты дальние края.
constexpr double kPinnedEvery = 5.0;
constexpr float kPinnedWithin = 3.0f;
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

// Ни в одну точку тела не попасть из ствола врага. Тогда и не увидеть: листва закрывает только взгляд, пуле она не мешает.
// От мин и осколков это не спасает, их в этом сценарии нет.
bool out_of_reach(const Scene& scene, const Pose& pose, const Pose& enemy) {
    const BodyShape& shape = game_catalog().body.at(pose);
    const Vec3 ahead{std::cos(pose.facing_rad), std::sin(pose.facing_rad), 0.0f};
    const Vec3 aside{-ahead.y, ahead.x, 0.0f};
    for (const float along : {-1.0f, 0.0f, 1.0f}) {
        for (const float across : {-1.0f, 0.0f, 1.0f}) {
            for (const float up : {0.3f, 1.0f}) {
                const Vec3 point = pose.position + ahead * (along * shape.half_length_m) + aside * (across * shape.half_width_m) +
                                   Vec3{0.0f, 0.0f, up * shape.top_m};
                if (clear_line(scene.setup.map, muzzle_position(enemy), point, false)) return false;
            }
        }
    }
    return true;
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

    // Укрыт в окопе или там, где враг не видит и не достанет пулей: лёжа за бруствером. Враг в этом сценарии с места не сходит,
    // поэтому для той же позы ответ прежний.
    std::optional<Pose> last;
    bool last_safe = false;
    const auto safe = [&](const Moment& m) {
        if (run.covered(m)) return true;
        const Pose& now = m.self.pose;
        if (!last || !(last->position == now.position) || last->facing_rad != now.facing_rad || last->stance != now.stance ||
            last->exposed != now.exposed) {
            last = now;
            last_safe = out_of_reach(run.scene, now, m.puppets.front().pose);
        }
        return last_safe;
    };
    report.forbidden("перевязывается на виду под огнём", run.any(kHit, kFireEnds, [&](const Moment& m) {
        return m.in_control() && m.under_way(ActionKind::BandageSelf) && !safe(m);
    }));
    report.forbidden("выбыл от царапины", run.any(kHit, run.end(), [](const Moment& m) {
        return m.self.condition != Condition::Active;
    }));
    // Кто прижат огнём, может лежать и не двигаться. Смотрим и после огня: пока он идёт, боец прижат всё время.
    double last_bullet = -kPinnedEvery;
    report.forbidden("без сильного испуга лежит без движения", run.longest(kHit, run.end(), [&](const Moment& m) {
        if (m.near_miss(kPinnedWithin)) last_bullet = m.t();
        if (m.t() - last_bullet < kPinnedEvery) return false;
        const bool idle = m.mind.activity.phase != ActionPhase::Running || m.under_way(ActionKind::Wait);
        return m.mind.state.fear_stage == FearStage::Composed && m.self.pose.stance == Stance::Prone && idle;
    }) >= 30.0);  // временное
    report.mostly("продолжает бой", run.shots(*wounded, kHit + 60.0) > 0, 0.5);  // «большинство» за минуту; временное
    report.mostly("перевязался в укрытии", treated && safe(run.at(*treated)), 0.5);  // временное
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
