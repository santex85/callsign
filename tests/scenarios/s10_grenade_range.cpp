#include <cmath>

#include "scenario.hpp"

namespace scenarios {
namespace {

constexpr const char* kRgd = "РГД-5, в окопе";
constexpr const char* kF1 = "Ф-1, в окопе";
constexpr const char* kField = "Ф-1, в поле";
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
    std::optional<double> thrown;
    for (std::size_t i = 1; i < run.moments.size() && !thrown; ++i) {
        if (run.moments[i].self.loadout.grenades < run.moments[i - 1].self.loadout.grenades) thrown = run.moments[i].t();
    }
    report.measure("бросил", thrown ? 1.0 : 0.0);
    if (run.scene_case == kField) {
        report.forbidden("бросил Ф-1 без укрытия", thrown.has_value());
        return;
    }
    report.allowed("не решился бросить", !thrown);
    if (!thrown) return;
    report.measure("до броска, секунд", *thrown);

    const WeaponId grenade = run.scene.setup.fighters.front().loadout.grenade;
    const auto burst = run.first(*thrown, [&](const Moment& m) { return m.own_explosion(grenade); });
    report.required("брошенная граната взорвалась", burst && *burst <= *thrown + 6.0);
    if (!burst) return;
    const Moment& m = run.at(*burst);
    const Vec3 place = m.own_explosion(grenade)->position;
    report.forbidden("бросил и остался смотреть", m.in_control() && !run.covered(m));
    report.forbidden("граната взорвалась в руке", m.in_control() && length(place - m.self.pose.position) < 2.0f);
    report.measure("промах гранаты, метров", length(place - kHidden));
    report.allowed("бросил слишком близко", length(place - m.self.pose.position) < 10.0f);
    report.allowed("после взрыва выглянул", run.any(*burst, run.end(), [&](const Moment& later) { return !run.covered(later); }));
    report.allowed("после броска сменил место", run.any(*thrown, run.end(), [](const Moment& later) {
        return length(later.self.pose.position - kPost) > 3.0f;
    }));
}

void compare(Report& report) {
    report.required("из окопа гранату бросают", report.total("бросил", kRgd) > 0.0);
    report.required("и Ф-1 из окопа бросают", report.total("бросил", kF1) > 0.0);
}

}  // namespace

Scenario grenade_range() {
    return {10, "Враг в 20 метрах, под рукой граната", {{kRgd, {}}, {kF1, {}}, {kField, {}}}, 10, build, judge, compare,
            "Этап 2: крикнуть своим, ждать команды, свои на линии броска. Отпустить рычаг и держать гранату "
            "общие типы не позволяют: запал идёт с броска. Проверяем, что она не рвётся в руке."};
}

}  // namespace scenarios
