#include <algorithm>
#include <cmath>
#include <vector>

#include "scenario.hpp"

namespace scenarios {
namespace {

constexpr const char* kRgd = "РГД-5, в окопе";
constexpr const char* kF1 = "Ф-1, в окопе";
constexpr const char* kField = "Ф-1, в поле";
constexpr double kFuze = 6.0;  // запал 3,2-4,2 с и запас на полёт; временное
constexpr Vec3 kHidden{50.0f, 41.0f, 0.0f};  // двадцать метров от бойца, за бугром

Scene build(const std::string& scene_case, const std::string& fighter, const Arsenal& arsenal, std::uint64_t seed) {
    Scene scene = make_scene(fighter, arsenal, seed);
    FighterSpec& subject = scene.subject();
    scene.seconds = 90.0;
    if (scene_case == kField) {
        subject.pose = pose_at({50.0f, 20.5f, 0.0f}, Stance::Standing, false, kNorth);
    } else {
        scene.dig(kMainTrench);
        scene.knows(kMainTrench);
        subject.pose = pose_at(kPost, Stance::Standing, true, kNorth);
    }
    subject.order = {OrderKind::Hold, subject.pose.position, 5.0f, RiskLimit::Normal};
    subject.loadout.grenade = scene_case == kRgd ? arsenal.rgd5 : arsenal.f1;
    subject.loadout.grenades = 2;
    scene.add_obstacle({46.0f, 39.0f, 0.0f}, {54.0f, 40.0f, 1.0f}, Material::Soil);  // бугор

    Contact contact;
    contact.subject = kEnemy;
    contact.side = Side::Theirs;
    contact.last_position = kHidden;
    contact.position_error_m = 1.0f;
    contact.confidence = 1.0f;
    subject.knowledge.contacts.push_back(contact);
    subject.knowledge.next_contact_id = 1;
    // Враг поднимается на секунду раз в двенадцать секунд, стреляет и снова ложится: автоматом его не достать.
    scene.add_puppet({[](double t) {
        const bool up = t >= 2.0 && std::fmod(t - 2.0, 12.0) < 1.0;
        return pose_at(kHidden, up ? Stance::Crouching : Stance::Prone, up, kSouth);
    }, bursts(2.5, 90.0, 12.0)});
    return scene;
}

void judge(const Run& run, Report& report) {
    const WeaponId grenade = run.scene.setup.fighters.front().loadout.grenade;
    std::vector<const Moment*> throws, bursts_seen;
    for (std::size_t i = 1; i < run.moments.size(); ++i) {
        const Moment& m = run.moments[i];
        if (m.self.loadout.grenades < run.moments[i - 1].self.loadout.grenades) throws.push_back(&m);
        if (m.own_explosion(grenade)) bursts_seen.push_back(&m);
    }
    report.measure("бросил", throws.empty() ? 0.0 : 1.0);
    if (run.scene_case == kField) {
        report.forbidden("бросил Ф-1 без укрытия",
                         std::any_of(throws.begin(), throws.end(), [](const Moment* m) { return m->in_control(); }));
        return;
    }
    report.allowed("не решился бросить", throws.empty());
    if (throws.empty()) return;
    report.measure("до броска, секунд", throws.front()->t());

    // Судим каждый бросок. Взрывы идут в том же порядке, что и броски.
    for (std::size_t i = 0; i < throws.size(); ++i) {
        if (throws[i]->t() + kFuze > run.end()) break;  // взорвётся уже после конца
        const bool burst = i < bursts_seen.size() && bursts_seen[i]->t() >= throws[i]->t() && bursts_seen[i]->t() <= throws[i]->t() + kFuze;
        report.required("брошенная граната взорвалась", burst);
        if (!burst) return;
        const Moment& m = *bursts_seen[i];
        const Vec3 place = m.own_explosion(grenade)->position;
        report.forbidden("бросил и остался смотреть", m.in_control() && !run.covered(m));
        report.forbidden("граната взорвалась в руке", m.in_control() && length(place - m.self.pose.position) < 2.0f);  // временное
        report.measure("промах гранаты, метров", length(place - kHidden));
        report.allowed("бросил слишком близко", length(place - m.self.pose.position) < 10.0f);
        report.allowed("после взрыва выглянул", run.any(m.t(), run.end(), [&](const Moment& later) { return !run.covered(later); }));
    }
    report.allowed("после броска сменил место", run.any(throws.front()->t(), run.end(), [](const Moment& later) {
        return length(later.self.pose.position - kPost) > 3.0f;
    }));
}

void compare(Report& report) {
    const double rgd = report.mean("бросил", kRgd), f1 = report.mean("бросил", kF1);
    report.compared("из окопа гранату бросают", rgd >= kSomeone, rgd, "не меньше 0,05");
    report.compared("и Ф-1 из окопа бросают", f1 >= kSomeone, f1, "не меньше 0,05");
}

}  // namespace

Scenario grenade_range() {
    return {10, "Враг в 20 метрах, под рукой граната", {{kRgd, {}}, {kF1, {}}, {kField, {}}}, build, judge, compare,
            "Этап 2: крикнуть своим, ждать команды, свои на линии броска. Отпустить рычаг и держать гранату "
            "общие типы не позволяют: запал идёт с броска. Проверяем, что она не рвётся в руке."};
}

}  // namespace scenarios
