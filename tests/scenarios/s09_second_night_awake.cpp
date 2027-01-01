#include <algorithm>
#include <set>

#include "scenario.hpp"

namespace scenarios {
namespace {

constexpr const char* kTired = "ночь, не спал";
constexpr const char* kRested = "ночь, выспался";
constexpr const char* kDay = "день, выспался";
constexpr const char* kFlare = "ночь, не спал, осветительная мина";
constexpr Tick kFlareTick = 400;
constexpr double kDropsWithin = 3.0;  // «когда взлетела»; временное
constexpr const char* kShootTired = "стрельба ночью, не спал";
constexpr const char* kShootRested = "стрельба ночью, выспался";
constexpr const char* kPause = "пять минут отдыха";
constexpr Vec3 kFrom{15.0f, 20.0f, 0.0f};
constexpr Vec3 kGoal{75.0f, 20.0f, 0.0f};
constexpr Vec3 kSentry{85.0f, 19.0f, 0.0f};

Scene build(const std::string& scene_case, const std::string& fighter, const Arsenal& arsenal, std::uint64_t seed) {
    Scene scene = make_scene(fighter, arsenal, seed);
    FighterSpec& subject = scene.subject();
    scene.setup.environment.light = scene_case == kDay ? 1.0f : 0.05f;  // ночь; временное
    if (scene_case == kTired || scene_case == kFlare || scene_case == kShootTired || scene_case == kPause) {
        subject.state.hours_awake = 30.0f;
        subject.state.fatigue = 0.7f;  // временное
    } else {
        subject.state.hours_awake = 2.0f;
    }
    if (scene_case == kPause) {
        scene.seconds = 300.0;
        scene.dig(kMainTrench);
        scene.knows(kMainTrench);
        subject.pose = pose_at(kPost, Stance::Prone, false, kNorth);
        return scene;
    }
    if (scene_case == kShootTired || scene_case == kShootRested) {
        // Меткость сравниваем с одного места: в пути уставший замечает врага ближе, и стрелять ему легче.
        scene.seconds = 60.0;
        subject.pose = pose_at({65.0f, 19.0f, 0.0f}, Stance::Crouching, true, 0.0f);
        subject.order = {OrderKind::Hold, subject.pose.position, 2.0f, RiskLimit::Normal};
        Contact contact;
        contact.subject = kEnemy;
        contact.side = Side::Theirs;
        contact.last_position = kSentry;
        contact.position_error_m = 1.0f;
        contact.confidence = 1.0f;
        subject.knowledge.contacts.push_back(contact);
        subject.knowledge.next_contact_id = 1;
        scene.add_puppet({[](double) { return pose_at(kSentry, Stance::Standing, false, 3.14159265f); }});
        return scene;
    }
    scene.seconds = 240.0;
    if (scene_case == kFlare && arsenal.flare) {
        scene.setup.scripted_flares.push_back({kFlareTick, *arsenal.flare, {45.0f, 10.0f, arsenal.flare_height_m}});
    }
    scene.add_obstacle({5.0f, 22.0f, 0.0f}, {95.0f, 24.0f, 3.0f}, Material::Foliage);  // посадка
    subject.pose = pose_at(kFrom, Stance::Standing, false, 0.0f);
    subject.order = {OrderKind::Take, kGoal, 2.0f, RiskLimit::Normal};
    // Враг стоит на пути неподвижно и молчит. Чем позже боец его заметит, тем ближе подойдёт.
    scene.add_puppet({[](double) { return pose_at(kSentry, Stance::Standing, false, 3.14159265f); }});
    return scene;
}

void judge(const Run& run, Report& report) {
    if (run.scene_case == kPause) {
        const float before = run.at(0.0).mind.state.fatigue, after = run.at(run.end()).mind.state.fatigue;
        report.forbidden("отдохнул за пять минут", after < 0.9f * before);  // временное
        return;
    }
    if (run.scene_case == kFlare) {
        // Отдельное условие: свет меняет и путь, и то, что видно, поэтому остальные сравнения идут без мины.
        const auto lit = run.first(0.0, [](const Moment& m) {
            return std::any_of(m.events.begin(), m.events.end(), [](const Event& e) { return std::holds_alternative<FlareLit>(e.body); });
        });
        if (!report.situation("осветительная мина загорелась", lit.has_value())) return;
        const bool was_up = run.at(*lit).self.pose.stance != Stance::Prone;
        // Упасть можно, но не обязательно. Сколько потом лежать и идёт ли дальше, здесь не судим.
        report.allowed("упал, когда взлетела осветительная мина", was_up && run.any(*lit, *lit + kDropsWithin, [](const Moment& m) {
            return m.self.pose.stance == Stance::Prone;
        }));
        return;
    }
    if (run.scene_case == kShootTired || run.scene_case == kShootRested) {
        report.measure("выстрелы", run.shots(0.0, run.end()));
        report.measure("попадания", run.hits(0.0, run.end()));
        return;
    }
    const auto noticed = run.first(0.0, [](const Moment& m) {
        const auto& contacts = m.mind.knowledge.contacts;
        return std::any_of(contacts.begin(), contacts.end(), [](const Contact& c) { return c.subject == kEnemy; });
    });
    // Не заметил совсем: ноль метров.
    report.measure("заметил врага с, метров", noticed ? length(run.at(*noticed).self.pose.position - kSentry) : 0.0);

    std::set<std::uint32_t> false_alarms;
    for (const Moment& m : run.moments) {
        for (const Contact& c : m.mind.knowledge.contacts) {
            if (c.side != Side::Ours && c.subject != kEnemy && length(c.last_position - kSentry) > 10.0f) false_alarms.insert(c.id);
        }
    }
    report.measure("ложных тревог", static_cast<double>(false_alarms.size()));

    const bool walked = run.any(0.0, run.end(), [](const Moment& m) { return length(m.self.pose.position - kFrom) > 10.0f; });
    report.mostly("идёт к позиции, даже без сна", walked || noticed, 0.9);  // временное
    report.allowed("останавливался послушать", walked && run.longest(5.0, noticed.value_or(run.end()), [](const Moment& m) {
        return m.speed() < 0.05f;
    }) > 1.0);
}

void compare(Report& report) {
    const auto distance = [&](const char* where) { return report.mean("заметил врага с, метров", where); };
    report.compared("ночью замечает врага ближе, чем днём", distance(kRested) < 0.8 * distance(kDay), distance(kRested) / distance(kDay),
                    "меньше 0,8 дневного расстояния");  // запас временный
    report.compared("без сна замечает врага позже, чем выспавшись", distance(kTired) < 0.9 * distance(kRested),
                    distance(kTired) / distance(kRested), "меньше 0,9 расстояния выспавшегося");  // запас временный
    const double tired = report.mean("ложных тревог", kTired), rested = report.mean("ложных тревог", kRested);
    report.compared("без сна чаще ошибается", tired > rested + 0.2, tired - rested, "больше на 0,2 тревоги за прогон");  // на прогон; временное
    const auto accuracy = [&](const char* where) { return report.total("попадания", where) / report.total("выстрелы", where); };
    // «Почти как обычно» в описании без числа; 0,7 временное.
    report.compared("по неподвижной цели без сна стреляет почти как обычно", accuracy(kShootTired) >= 0.7 * accuracy(kShootRested),
                    accuracy(kShootTired) / accuracy(kShootRested), "не меньше 0,7 меткости выспавшегося");
}

}  // namespace

Scenario second_night_awake() {
    return {9, "Вторые сутки без сна, движение в темноте", {{kTired, {}}, {kFlare, {}, true}, {kRested, {}}, {kDay, {}}, {kShootTired, {}}, {kShootRested, {}}, {kPause, {}}}, build, judge,
            compare,
            "Этап 2: забыть часть приказа и переспросить."};
}

}  // namespace scenarios
