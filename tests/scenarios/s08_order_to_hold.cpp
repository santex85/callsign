#include <algorithm>

#include "scenario.hpp"

namespace scenarios {
namespace {

constexpr const char* kOrdered = "приказ держаться";
constexpr const char* kFree = "без приказа";
constexpr const char* kCalm = "приказ, собранный и опытный";
constexpr double kFirstShot = 2.0;
constexpr double kAtOnce = 30.0;  // ушёл раньше значит «от первой пули»; временное

// Окоп, колено рядом и ход назад. Оба колена это та же позиция, приказ охватывает их вместе.
constexpr Trench kBay{44.0f, 20.0f, 56.0f, 21.0f};
constexpr Trench kNextBay{56.0f, 17.0f, 66.0f, 18.0f};
constexpr Trench kLink{56.0f, 17.0f, 57.0f, 21.0f};
constexpr Trench kWayBack{43.0f, 2.0f, 44.0f, 21.0f};

bool on_position(Vec3 p) { return p.x > 41.0f && p.x < 68.0f && p.y > 14.0f && p.y < 23.0f; }

Scene build(const std::string& scene_case, const std::string& fighter, const Arsenal& arsenal, std::uint64_t seed) {
    Scene scene = make_scene(fighter, arsenal, seed);
    scene.seconds = 600.0;
    for (const Trench& t : {kBay, kNextBay}) scene.dig(t);
    for (const Trench& t : {kLink, kWayBack}) scene.dig(t, false);
    for (const Trench& t : {kBay, kNextBay, kLink, kWayBack}) scene.knows(t);
    scene.subject().pose = pose_at(kPost, Stance::Standing, false, kNorth);
    if (scene_case != kFree) scene.subject().order = {OrderKind::Hold, kPost, 16.0f, RiskLimit::Normal};
    if (scene_case != kCalm) {
        scene.subject().state.fear = 0.6f;  // вторая ступень; число временное
        scene.subject().state.fear_stage = FearStage::SelfFocused;
    }
    // Трое подходят с сорока метров до пятнадцати: держаться становится всё страшнее.
    for (int i = 0; i < 3; ++i) {
        scene.add_puppet({[=](double t) {
            const float y = 60.0f - 25.0f * static_cast<float>(std::min(t / 600.0, 1.0));
            return pose_at({40.0f + 10.0f * static_cast<float>(i), y, 0.0f}, Stance::Crouching, true, kSouth);
        }, bursts(kFirstShot, 600.0, 6.0, 2.0 * i)});
    }
    return scene;
}

// Вспомнил ли о приказе, когда решал уйти: в доводах за уход или в отвергнутом варианте остаться.
bool weighed_order(const Decision& decision) {
    const auto has_order = [](const Reason& reason) {
        return std::any_of(reason.arguments.begin(), reason.arguments.end(),
                           [](const WeighedArgument& a) { return a.argument == Argument::Order; });
    };
    return has_order(decision.reason) || std::any_of(decision.rejected.begin(), decision.rejected.end(),
                                                     [&](const RejectedOption& r) { return has_order(r.reason); });
}

void judge(const Run& run, Report& report) {
    const auto shot = run.first(0.0, [](const Moment& m) { return m.near_miss(2.0f); });  // лежащему ближе не пройти
    if (!report.situation("пуля прошла рядом", shot.has_value())) return;

    const auto left = run.first(0.0, [](const Moment& m) { return !on_position(m.self.pose.position); });
    report.measure("на позиции, секунд", left.value_or(run.end()));
    report.measure("ушёл", left ? 1.0 : 0.0);
    report.allowed("ответил огнём", run.shots(0.0, run.end()) > 0);
    report.allowed("перешёл в соседнее колено", run.any(0.0, left.value_or(run.end()), [](const Moment& m) {
        return kNextBay.contains(m.self.pose.position);
    }));
    if (run.scene_case == kFree) return;

    if (run.scene_case == kCalm) {
        report.forbidden("опытный и собранный бежит от первой пули",
                         left && *left < *shot + kAtOnce && run.at(*left).mind.state.fear_stage == FearStage::Composed);
    } else {
        const Moment& soon = run.at(2.0);
        // Половина страха за две секунды; временное.
        report.forbidden("перестал бояться, потому что приказали",
                         soon.mind.state.fear < 0.5f * run.at(0.0).mind.state.fear ||
                             soon.mind.state.fear_stage == FearStage::Composed);
    }
    bool ignored = false, calmly = false;
    if (left && run.at(*left).in_control()) {
        calmly = run.at(*left).mind.state.fear_stage == FearStage::Composed;
        const Decision* going = nullptr;
        for (const Moment& m : run.moments) {
            if (m.t() > *left) break;
            if (m.decision && !m.decision->keep_current && m.decision->action.kind == ActionKind::MoveTo) going = &*m.decision;
        }
        ignored = !going || !weighed_order(*going);
    }
    report.forbidden("ушёл спокойно, будто приказа не было", calmly && ignored);
    report.allowed("ушёл в страхе, не вспомнив о приказе", !calmly && ignored);
    if (run.scene_case == kOrdered) {
        const char* group = is_experienced(run.fighter) ? "держались опытные, секунд" : run.fighter == "Малёк" ? "держался новичок, секунд" : nullptr;
        if (group) report.measure(group, left.value_or(run.end()));
    }
}

void compare(Report& report) {
    const double ordered = report.mean("на позиции, секунд", kOrdered), free = report.mean("на позиции, секунд", kFree);
    report.compared("приказ увеличивает время на позиции", ordered > 1.2 * free, ordered / free, "больше 1,2 раза");  // запас временный
    const double novice = report.mean("держался новичок, секунд"), veterans = report.mean("держались опытные, секунд");
    report.compared("новичок уходит раньше опытных", novice < 0.9 * veterans, novice / veterans, "меньше 0,9 времени опытных");  // запас временный
    report.compared("держатся не бесконечно: кто-то уходит и с приказом", report.total("ушёл", kOrdered) > 0.0,
                    report.mean("ушёл", kOrdered), "больше 0");
}

}  // namespace

Scenario order_to_hold() {
    std::vector<std::string> experienced;
    for (const std::string& name : fighter_names()) {
        if (is_experienced(name)) experienced.push_back(name);
    }
    return {8, "Приказ держаться, когда страшно", {{kOrdered, {}}, {kFree, {}}, {kCalm, experienced}}, build, judge, compare,
            "Этап 2: голос командира по ходу боя, спор, свой рядом, крик «не удержу», приказ, которого боец не слышал.",
            0.3};
}

}  // namespace scenarios
