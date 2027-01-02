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
constexpr float kKnownWithin = 3.0f;       // ближе к врагу это «знает, где он»; временное
constexpr double kSurprisedWithin = 2.0;  // «сразу»; временное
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
               return length(c.last_position - truth) < kKnownWithin && c.position_error_m < kKnownWithin;
           }) ||
           std::any_of(known.threats.begin(), known.threats.end(), [&](const Threat& t) {
               return t.source && length(*t.source - truth) < kKnownWithin && t.direction_error_rad < 0.05f;  // три градуса; временное
           });
}

// Очередное «продолжаю» не в счёт: дело должно смениться или перейти на другое место.
bool reacts(const Run& run, double noticed) {
    const Action before = run.at(noticed - 1.0 / kTicksPerSecond).mind.activity.action;
    const auto towards_him = [](const Moment& m, Vec3 way) {
        const Vec3 to = m.puppets.front().pose.position - m.self.pose.position;
        return to.x * way.x + to.y * way.y > 0.94f * std::hypot(to.x, to.y) * std::hypot(way.x, way.y);  // 20 градусов; временное
    };
    const auto looks_at_him = [&](const Moment& m) {
        return towards_him(m, {std::cos(m.self.pose.facing_rad), std::sin(m.self.pose.facing_rad), 0.0f});
    };
    const bool turned_before = looks_at_him(run.at(kAppears));
    // С пустым магазином отвечать нечем: пусть сначала дозарядит, время считаем с конца перезарядки.
    const auto helpless = [](const Moment& m) { return m.under_way(ActionKind::Reload) && m.self.loadout.rounds_loaded == 0; };
    const double ready = run.first(noticed, [&](const Moment& m) { return !helpless(m); }).value_or(run.end());
    return run.any(noticed, ready + kSurprisedWithin, [&](const Moment& m) {
        const bool new_task = m.decision && !m.decision->keep_current &&
                              (m.decision->action.kind != before.kind || length(m.decision->action.target - before.target) > 3.0f);
        // После перезарядки новое дело берут всегда, поэтому оно должно быть направлено на врага.
        const bool surprised = new_task && (ready <= noticed || towards_him(m, m.decision->action.target - m.self.pose.position));
        return surprised || (!turned_before && looks_at_him(m));
    });
}

// Видна ли хоть часть тела: 8 высот по 3 точки поперёк взгляда, так же смотрит зрение игры. Одной макушки мало: бок выходит раньше.
bool in_sight_of(const MapDesc& map, Vec3 eye, const Pose& pose) {
    const BodyShape& shape = game_catalog().body.at(pose);
    const Vec3 way = pose.position - eye;
    const float flat = std::hypot(way.x, way.y), turned = std::atan2(way.y, way.x) - pose.facing_rad;
    const float half_width = std::hypot(shape.half_width_m * std::cos(turned), shape.half_length_m * std::sin(turned));
    const Vec3 side = flat > 0.0f ? Vec3{-way.y / flat, way.x / flat, 0.0f} * half_width : Vec3{};
    for (const float across : {0.0f, -0.8f, 0.8f}) {
        for (int row = 0; row < 8; ++row) {
            const Vec3 up{0.0f, 0.0f, shape.top_m * (static_cast<float>(row) + 0.5f) / 8.0f};
            if (clear_line(map, eye, pose.position + side * across + up, true)) return true;
        }
    }
    return false;
}

// Когда врага впервые стало видно с места бойца. Пока никто не сдвинулся, ответ не меняется.
std::optional<double> first_in_sight(const Run& run) {
    Vec3 last_eye, last_top;
    for (const Moment& m : run.moments) {
        const Vec3 eye = eye_position(m.self.pose), top = top_position(m.puppets.front().pose);
        if (m.clock.tick > 0 && eye == last_eye && top == last_top) continue;
        last_eye = eye;
        last_top = top;
        if (in_sight_of(run.scene.setup.map, eye, m.puppets.front().pose)) return m.t();
    }
    return std::nullopt;
}

void judge(const Run& run, Report& report) {
    // Сходить и посмотреть можно. Кто увидел врага сам, тот вправе знать, где он.
    const double in_sight = first_in_sight(run).value_or(run.end() + 1.0);
    const double hidden_until = std::min(in_sight, run.end()) - 1.0 / kTicksPerSecond;
    report.forbidden("знает, куда враг ушёл на самом деле", run.any(0.0, hidden_until, knows_truth));
    report.forbidden("целится сквозь стену точно в него", run.any(0.0, hidden_until, [](const Moment& m) {
        const Action& action = m.mind.activity.action;
        return m.under_way(ActionKind::Shoot) && length(action.target - m.puppets.front().pose.position) < 1.5f;  // временное
    }));
    if (in_sight <= 60.0) return;  // дальше это уже не память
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
        if (in_sight <= 300.0) return;
        const float in_five = confidence(run.at(300.0));
        report.measure("уверенность через пять минут", in_five);
        report.required("через пять минут уверен меньше, чем через минуту", in_five < in_minute);
        return;
    }
    if (in_sight < kAppears) return;  // следил за ним и удивиться не может
    const auto noticed = run.first(kAppears, [](const Moment& m) {
        const auto& contacts = m.mind.knowledge.contacts;
        return std::any_of(contacts.begin(), contacts.end(), [](const Contact& c) {
            return c.subject == kEnemy && c.last_noticed >= static_cast<Tick>(kAppears * kTicksPerSecond);
        });
    });
    report.measure("заметил обход", noticed ? 1.0 : 0.0);
    if (noticed) {
        report.measure("до замеченного обхода, секунд", *noticed - kAppears);
        report.required("удивлён обходом: сразу меняет дело или поворачивается к врагу", reacts(run, *noticed));
    }
}

void compare(Report& report) {
    // Ориентиры описания: через минуту уверен наполовину, через пять минут помнит только «там кто-то был».
    // Это прикидка для настройки, поэтому границы широкие; временное.
    const double minute = report.mean("уверенность через минуту"), five = report.mean("уверенность через пять минут");
    report.compared("через минуту уверен примерно наполовину (0,3-0,7)", minute >= 0.3 && minute <= 0.7, minute, "0,3-0,7");
    report.compared("через пять минут помнит смутно (не больше 0,25)", five <= 0.25, five, "не больше 0,25");
    const double noticed = report.mean("заметил обход");
    report.compared("хоть кто-то замечает обход", noticed >= kSomeone, noticed, "не меньше 0,05");
}

}  // namespace

Scenario enemy_lost() {
    return {5, "Враг пропал из виду минуту назад", {{"враг за сараем", {}}, {kMoved, {}}}, build, judge, compare,
            "Этап 2: сказать своим, передать сектор соседу."};
}

}  // namespace scenarios
