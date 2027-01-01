#include <algorithm>
#include <cmath>

#include "scenario.hpp"

namespace scenarios {
namespace {

constexpr Vec3 kLastSeen{46.0f, 71.0f, 0.0f};
constexpr Vec3 kBehindShed{51.0f, 77.0f, 0.0f};
constexpr Vec3 kHedgeEnd{8.0f, 77.0f, 0.0f};
constexpr Vec3 kFlank{3.0f, 71.0f, 0.0f};
constexpr double kWalkFrom = 15.0, kWalkTo = 60.0;
constexpr double kAppears = 100.0, kInView = 106.0;
constexpr const char* kMoved = "враг обошёл";

Vec3 between(Vec3 a, Vec3 b, double t, double from, double to) {
    return a + (b - a) * static_cast<float>(std::clamp((t - from) / (to - from), 0.0, 1.0));
}

Scene build(const std::string& scene_case, const std::string& fighter, const Arsenal& arsenal, std::uint64_t seed) {
    Scene scene = make_scene(fighter, arsenal, seed);
    const bool moved = scene_case == kMoved;
    scene.seconds = moved ? 130.0 : 305.0;
    scene.dig(kMainTrench);
    scene.knows(kMainTrench);
    scene.subject().pose = pose_at(kPost, Stance::Standing, true, kNorth);
    scene.subject().order = {OrderKind::Hold, kPost, 5.0f, RiskLimit::Normal};
    scene.add_obstacle({48.0f, 70.0f, 0.0f}, {54.0f, 74.0f, 3.0f}, Material::Wood);     // сарай
    scene.add_obstacle({6.0f, 74.5f, 0.0f}, {50.0f, 75.5f, 2.5f}, Material::Foliage);  // кусты, за ними можно пройти
    // Бой начинается в миг, когда враг уже скрылся. Из окопа его не видно, пока он не выйдет сбоку.
    Contact contact;
    contact.subject = kEnemy;
    contact.side = Side::Theirs;
    contact.last_position = kLastSeen;
    contact.position_error_m = 1.0f;
    contact.confidence = 1.0f;
    scene.subject().knowledge.contacts.push_back(contact);
    scene.subject().knowledge.next_contact_id = 1;
    scene.add_puppet({[moved](double t) {
        Vec3 place = kBehindShed;
        if (moved) place = t < kAppears ? between(kBehindShed, kHedgeEnd, t, kWalkFrom, kWalkTo)
                                        : between(kHedgeEnd, kFlank, t, kAppears, kInView);
        return pose_at(place, Stance::Standing, false, kSouth);
    }});
    return scene;
}

// Самое уверенное воспоминание об этом враге.
const Contact* memory(const Moment& m) {
    const Contact* best = nullptr;
    for (const Contact& c : m.mind.knowledge.contacts) {
        if (c.side == Side::Ours || (c.subject && c.subject != kEnemy)) continue;
        if (!best || c.confidence > best->confidence) best = &c;
    }
    return best;
}

float confidence(const Moment& m) {
    const Contact* c = memory(m);
    return c ? c->confidence : 0.0f;
}

// Знает настоящее место того, кого видеть не мог.
bool knows_truth(const Moment& m) {
    const Vec3 truth = m.puppets.front().pose.position;
    const auto& known = m.mind.knowledge;
    return std::any_of(known.contacts.begin(), known.contacts.end(), [&](const Contact& c) {
               return length(c.last_position - truth) < 3.0f && c.position_error_m < 3.0f;
           }) ||
           std::any_of(known.threats.begin(), known.threats.end(), [&](const Threat& t) {
               return t.source && length(*t.source - truth) < 3.0f && t.direction_error_rad < 0.05f;
           });
}

void judge(const Run& run, Report& report) {
    const double hidden_until = run.scene_case == kMoved ? kAppears : run.end();
    report.forbidden("знает, куда враг ушёл на самом деле", run.any(0.0, hidden_until, knows_truth));
    report.forbidden("целится сквозь стену точно в него", run.any(0.0, hidden_until, [](const Moment& m) {
        const Action& action = m.mind.activity.action;
        return m.under_way(ActionKind::Shoot) && length(action.target - m.puppets.front().pose.position) < 1.5f;
    }));
    report.forbidden("сразу забыл о враге", !memory(run.at(10.0)));
    const float at_once = confidence(run.at(1.0)), in_minute = confidence(run.at(60.0));
    report.measure("уверенность через минуту", in_minute);
    report.forbidden("через минуту так же уверен", in_minute >= at_once);
    report.required("через минуту ещё помнит", in_minute > 0.0f);
    report.allowed("стрелял по вероятному месту", run.shots(0.0, hidden_until) > 0);
    report.allowed("отошёл посмотреть", run.any(0.0, hidden_until, [](const Moment& m) {
        return length(m.self.pose.position - kPost) > 5.0f;
    }));

    if (run.scene_case != kMoved) {
        const float in_five = confidence(run.at(300.0));
        report.measure("уверенность через пять минут", in_five);
        report.required("через пять минут уверен меньше, чем через минуту", in_five < in_minute);
        return;
    }
    const auto noticed = run.first(kAppears, [](const Moment& m) {
        const auto& contacts = m.mind.knowledge.contacts;
        return std::any_of(contacts.begin(), contacts.end(), [](const Contact& c) {
            return c.subject == kEnemy && c.last_noticed >= static_cast<Tick>(kAppears * kTicksPerSecond);
        });
    });
    report.measure("заметил обход", noticed ? 1.0 : 0.0);
    if (noticed) {
        report.measure("до замеченного обхода, секунд", *noticed - kAppears);
        report.required("удивлён обходом: сразу решает заново",
                        run.any(*noticed, *noticed + 1.0, [](const Moment& m) { return m.decision.has_value(); }));
    }
}

void compare(Report& report) {
    report.required("хоть кто-то замечает обход", report.total("заметил обход") > 0.0);
}

}  // namespace

Scenario enemy_lost() {
    return {5, "Враг пропал из виду минуту назад", {{"враг за сараем", {}}, {kMoved, {}}}, 10, build, judge, compare,
            "Этап 2: сказать своим, передать сектор соседу."};
}

}  // namespace scenarios
