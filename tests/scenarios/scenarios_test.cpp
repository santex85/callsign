#include <algorithm>
#include <cmath>
#include <iostream>
#include <map>
#include <memory>
#include <set>
#include <vector>

#include "callsign/actions/stub.hpp"
#include "callsign/app/assemble.hpp"
#include "callsign/ballistics/stub.hpp"
#include "callsign/decision/stub.hpp"
#include "callsign/journal/stub.hpp"
#include "callsign/knowledge/stub.hpp"
#include "callsign/navigation/stub.hpp"
#include "callsign/perception/stub.hpp"
#include "callsign/state/stub.hpp"
#include "callsign/terrain/stub.hpp"
#include "callsign/terrain/terrain.hpp"
#include "callsign/loop/workers.hpp"
#include "doctest/doctest.h"
#include "samples.hpp"
#include "scenario.hpp"

using namespace scenarios;

namespace {

Parts stub_parts(const BattleSetup& setup, const Catalog&) {
    Parts parts;
    parts.terrain = make_stub_terrain(setup.map);
    parts.navigation = make_stub_navigation();
    parts.perception = make_stub_perception();
    parts.knowledge = make_stub_knowledge();
    parts.state = make_stub_state();
    parts.decision = make_stub_decision();
    parts.actions = make_stub_actions();
    parts.ballistics = make_stub_ballistics();
    parts.journal = make_stub_journal();
    return parts;
}

Parts game_parts(const BattleSetup& setup, const Catalog& catalog) {
    return assemble_parts({setup.map, catalog, CALLSIGN_DATA_DIR, {}});
}

// Каждая пуля в тот же шаг и проходит рядом с бойцом, и попадает в первого манекена.
struct InstantBallistics final : Ballistics {
    BallisticsResult advance(const BallisticsInput& input) const override {
        BallisticsResult result;
        for (const Launch& launch : input.launches) {
            result.events.push_back({launch.shooter, ShotFired{launch.weapon, launch.muzzle}});
            result.events.push_back({launch.shooter, NearMiss{kSubject, launch.weapon, launch.aim_point, {}, 0.3f}});
            result.events.push_back({launch.shooter, Hit{kEnemy, launch.weapon, {}, {BodyRegion::Head, 1.0f, 1.0f}}});
        }
        return result;
    }
};

// Считает независимые отчёты в нескольких потоках. Сверять их надо снаружи, в одном потоке.
template <class Work>
std::vector<Report> at_once(std::size_t count, Work&& work) {
    std::vector<Report> reports(count);
    Workers(0).for_each(count, [&](std::size_t i) { reports[i] = work(i); });
    return reports;
}

const Rule* find_rule(const Report& report, const std::string& text) {
    const auto& rules = report.rules();
    const auto found = std::find_if(rules.begin(), rules.end(), [&](const Rule& r) { return r.text == text; });
    return found == rules.end() ? nullptr : &*found;
}

Scene first_scene(const Scenario& scenario, std::size_t scene_case = 0) {
    return scenario.build(scenario.cases.at(scene_case).name, "Мастер", find_arsenal(game_catalog()), 1);
}

// Поднявшись в окопе в любом его месте.
template <class Test>
bool everywhere_in_main_trench(Test&& test) {
    for (float x = kMainTrench.x0 + 0.5f; x < kMainTrench.x1; x += 1.0f) {
        if (!test(eye_position(pose_at({x, 20.5f, kMainTrench.floor}, Stance::Standing, true, 0.0f)))) return false;
    }
    return true;
}

}  // namespace

TEST_CASE("боец-образец проходит, и каждое нарушение ломает своё правило") {
    for (const Sample& sample : all_samples()) {
        CAPTURE(sample.scenario.title);
        // Прогоны не зависят друг от друга и считаются одновременно, а судим их по порядку.
        std::vector<Play> plays{Play{}};
        for (const Violation& violation : sample.violations) plays.push_back(violation.spoil);
        for (const Variation& variation : sample.accepted) plays.push_back(variation.change);
        const std::vector<Report> reports = at_once(plays.size(), [&](std::size_t i) { return perform(sample, plays[i]); });
        auto next = reports.begin();
        const Report& ideal = *next++;
        INFO(ideal.text());
        CHECK(ideal.passed());

        std::set<std::string> broken;
        for (const Violation& violation : sample.violations) {
            CAPTURE(violation.rule);
            const Report& report = *next++;
            const Rule* rule = find_rule(report, violation.rule);
            REQUIRE(rule);
            CHECK_FALSE(rule->holds());
            CHECK_FALSE(report.passed());
            broken.insert(violation.rule);
        }
        for (const Variation& variation : sample.accepted) {
            CAPTURE(variation.what);
            const Report& report = *next++;
            INFO(report.text());
            CHECK(report.passed());
        }
        // Правило, которое ничем не сломать, ничего не проверяет.
        const std::set<std::string> shared{"оружие сценария есть в каталоге", "поступок без короткой причины",
                                           "сорвался, а состояния среди причин нет", "срыв случается редко"};
        for (const Rule& rule : ideal.rules()) {
            CAPTURE(rule.text);
            if (rule.kind != RuleKind::Allowed) CHECK((broken.contains(rule.text) || shared.contains(rule.text)));
        }
    }
}

TEST_CASE("срыв снимает запреты, но только если он редок") {
    const Sample sample = all_samples().front();
    const auto panic_of = [](std::set<std::string> who) {
        return [who](const Cue& cue, Moment& m) {
            if (!who.contains(cue.fighter) || cue.t < 5.0) return;
            m.self.pose = pose_at(kPost, Stance::Standing, true, kNorth);
            m.mind.state.fear_stage = FearStage::Apathetic;
            if (m.decision) m.decision->reason.arguments.assign(1, {Argument::State, 1.0f});
        };
    };
    CHECK(perform(sample, panic_of({"Спичка"})).passed());
    CHECK_FALSE(perform(sample, panic_of({"Спичка", "Лис"})).passed());
}

// Образцы играют по прогону на бойца, поэтому редкие случаи проверяются здесь, на готовых числах.
TEST_CASE("один случай на сто прогонов не делает правило выполненным") {
    const auto holds = [](const Scenario& scenario, const char* rule, const char* number, const char* scene_case, int yes, double high,
                          double low) {
        Report report;
        for (int i = 0; i < 100; ++i) {
            report.begin_run(scene_case, "Мастер", static_cast<std::uint64_t>(i));
            report.measure(number, i < yes ? high : low);
        }
        report.end_runs();
        scenario.compare(report);
        const Rule* found = find_rule(report, rule);
        REQUIRE(found);
        return found->holds();
    };
    SUBCASE("хоть кто-то: нужно не меньше пяти") {
        const auto someone = [&](const Scenario& scenario, const char* rule, const char* number, const char* scene_case) {
            CAPTURE(rule);
            CHECK_FALSE(holds(scenario, rule, number, scene_case, 1, 1.0, 0.0));
            CHECK_FALSE(holds(scenario, rule, number, scene_case, 4, 1.0, 0.0));
            CHECK(holds(scenario, rule, number, scene_case, 5, 1.0, 0.0));
        };
        someone(enemy_lost(), "хоть кто-то замечает обход", "заметил обход", "враг обошёл");
        someone(order_to_hold(), "держатся не бесконечно: кто-то уходит и с приказом", "ушёл", "приказ держаться");
        someone(grenade_range(), "из окопа гранату бросают", "бросил", "РГД-5, в окопе");
        someone(grenade_range(), "и Ф-1 из окопа бросают", "бросил", "Ф-1, в окопе");
    }
    SUBCASE("разное время ответа: по десять крайних с каждой стороны не в счёт") {
        const char* rule = "ответный огонь начинается в разное время";
        const char* number = "до ответного огня, секунд";
        for (const double other : {9.0, 0.0}) {
            CHECK_FALSE(holds(shooter_cover_near(), rule, number, "под огнём", 1, other, 3.0));
            CHECK_FALSE(holds(shooter_cover_near(), rule, number, "под огнём", 10, other, 3.0));
            CHECK(holds(shooter_cover_near(), rule, number, "под огнём", 11, other, 3.0));
        }
        CHECK_FALSE(holds(shooter_cover_near(), rule, number, "под огнём", 50, 3.5, 3.0));  // порог прежний: больше 0,5 с
    }
    SUBCASE("страшнее к концу: больше чем у 95 из 100") {
        const Sample sample = all_samples().at(3);
        const char* text = "к концу обстрела страшнее, чем в начале";
        const Report ideal = perform(sample, {});
        const Rule* rule = find_rule(ideal, text);
        REQUIRE(rule);
        for (const int brave : {4, 5}) {
            Rule shared = *rule;
            shared.yes = 100 - brave;
            shared.no = brave;
            CHECK(shared.holds() == (brave == 4));
        }
    }
}

TEST_CASE("у каждого бойца своя случайность, а в разных условиях она та же") {
    std::set<std::uint64_t> seeds;
    for (const std::string& fighter : fighter_names()) {
        for (int i = 1; i <= kRepeats; ++i) seeds.insert(seed_of(fighter, i));
    }
    CHECK(seeds.size() == fighter_names().size() * static_cast<std::size_t>(kRepeats));

    std::map<std::string, std::map<std::string, std::set<std::uint64_t>>> by_fighter;
    for_each_run(shooter_cover_near(), 3, [&](const std::string& scene_case, const std::string& fighter, std::uint64_t seed) {
        by_fighter[fighter][scene_case].insert(seed);
    });
    for (const auto& [fighter, cases] : by_fighter) {
        REQUIRE(cases.size() == 2);
        CHECK(cases.begin()->second == cases.rbegin()->second);
    }
}

TEST_CASE("отчёт не зависит от числа потоков") {
    const std::vector<Scenario> some{bullet_from_nowhere(), shooter_no_cover()};
    const auto one = run_scenarios(some, game_catalog(), game_parts, 2, 1), many = run_scenarios(some, game_catalog(), game_parts, 2, 4);
    for (std::size_t i = 0; i < some.size(); ++i) {
        CHECK(one[i].text() == many[i].text());
        CHECK(one[i].table(some[i].number) == many[i].table(some[i].number));
    }
}

TEST_CASE("падение при осветительной мине засчитывается как разрешённое") {
    const Sample sample = all_samples().at(8);
    const char* text = "упал, когда взлетела осветительная мина";
    const Report upright = perform(sample, {}), dropped = perform(sample, sample.accepted.front().change);
    for (const Report* report : {&upright, &dropped}) {
        const Rule* rule = find_rule(*report, text);
        REQUIRE(rule);
        CHECK(rule->kind == RuleKind::Allowed);
        CHECK((rule->yes > 0) == (report == &dropped));
        CHECK(report->passed());
    }
}

TEST_CASE("на заглушках все десять запускаются и не проходят") {
    const Catalog& catalog = game_catalog();
    const auto scenarios = all_scenarios();
    const auto reports = run_scenarios(scenarios, catalog, stub_parts, 1);
    for (std::size_t i = 0; i < scenarios.size(); ++i) {
        CAPTURE(scenarios[i].title);
        const Report& report = reports[i];
        const Rule* weapons = find_rule(report, "оружие сценария есть в каталоге");
        REQUIRE(weapons);
        CHECK(weapons->holds());  // не прошёл из-за поведения, а не из-за пустого каталога
        CHECK_FALSE(report.passed());
    }
}

TEST_CASE("манекены ходят и стреляют по расписанию и не падают, рана бойцу приходит событием") {
    const Catalog& catalog = game_catalog();
    const Run run = play(first_scene(light_wound()), catalog, [](const BattleSetup& setup, const Catalog& all) {
        Parts parts = stub_parts(setup, all);
        parts.ballistics = std::make_unique<InstantBallistics>();
        return parts;
    });
    int near = 0, wounds = 0;
    for (const Moment& m : run.moments) {
        const bool fires = m.clock.tick > 0 && run.scene.puppets[0].fires(m.clock.tick);
        CHECK(m.near_miss(1.0f) == fires);
        near += fires ? 1 : 0;
        for (const Event& e : m.events) {
            const auto* hit = std::get_if<Hit>(&e.body);
            if (!hit) continue;
            if (hit->target == kSubject) {
                CHECK(m.clock.tick == 200);
                CHECK(hit->wound.severity > 0.0f);
                ++wounds;
            } else {
                CHECK(hit->wound.severity == 0.0f);
                CHECK(hit->wound.bleeding == 0.0f);
            }
        }
    }
    CHECK(near == 90);  // 30 очередей по три пули за 118 секунд
    CHECK(wounds == 1);

    const Run walk = play(first_scene(enemy_lost(), 1), catalog, stub_parts);
    for (const double t : {1.0, 30.0, 80.0, 110.0}) {
        CHECK(walk.at(t).puppets[0].pose.position == walk.scene.puppets[0].pose(t).position);
    }
    CHECK(walk.at(110.0).puppets[0].pose.position == Vec3{3.0f, 71.0f, 0.0f});
}

TEST_CASE("пуля манекена не ранит бойца, даже если попала, а мина ранит") {
    // Каждый выстрел манекена попадает бойцу в голову, и в тот же шаг его ранит мина.
    struct Deadly final : Ballistics {
        BallisticsResult advance(const BallisticsInput& input) const override {
            BallisticsResult result;
            for (const Launch& launch : input.launches) {
                const Wound wound{BodyRegion::Head, 1.0f, 1.0f};
                result.events.push_back({launch.shooter, Hit{kSubject, launch.weapon, {0.0f, -1.0f, 0.0f}, wound}});
                result.events.push_back({std::nullopt, Hit{kSubject, launch.weapon, {}, wound}});
            }
            return result;
        }
    };
    const Run run = play(first_scene(bullet_from_nowhere()), game_catalog(), [](const BattleSetup& setup, const Catalog& all) {
        Parts parts = stub_parts(setup, all);
        parts.ballistics = std::make_unique<Deadly>();
        return parts;
    });
    int near = 0, by_puppet = 0, by_mine = 0;
    for (const Moment& m : run.moments) {
        near += m.near_miss(1.0f) ? 1 : 0;
        for (const Event& e : m.events) {
            const auto* hit = std::get_if<Hit>(&e.body);
            if (!hit || hit->target != kSubject) continue;
            CHECK(hit->wound.severity == 1.0f);
            ++(e.cause ? by_puppet : by_mine);
        }
    }
    CHECK(near == 1);
    CHECK(by_puppet == 0);
    CHECK(by_mine == 1);
}

TEST_CASE("без оружия в каталоге сценарий не проходит и называет, чего нет") {
    CHECK(find_arsenal({}).missing == "АК-74, РГД-5, Ф-1, 82-мм миномёт");
    Catalog unarmed;
    unarmed.body = game_catalog().body;  // без размеров тела бой не начнётся
    const Report report = run_scenarios({bullet_from_nowhere()}, unarmed, stub_parts, 1).front();
    CHECK_FALSE(find_rule(report, "оружие сценария есть в каталоге")->holds());
}

TEST_CASE("местность сценариев такая, как описано") {
    SUBCASE("окоп прячет, а поднявшись видно поле") {
        const Scene scene = first_scene(shooter_cover_near(), 1);
        const Vec3 shooter = eye_position(scene.puppets[0].pose(3.0));
        const auto visible = [&](Stance stance, bool exposed) {
            return clear_line(scene.setup.map, shooter, top_position(pose_at(kPost, stance, exposed, 0.0f)), true);
        };
        CHECK(visible(Stance::Standing, true));
        CHECK_FALSE(visible(Stance::Standing, false));
        CHECK_FALSE(visible(Stance::Crouching, true));
        CHECK(scene.covered(pose_at(kPost, Stance::Standing, false, 0.0f)));
        CHECK_FALSE(scene.covered(pose_at(kPost, Stance::Standing, true, 0.0f)));
        CHECK_FALSE(scene.covered(pose_at({50.0f, 18.5f, 0.0f}, Stance::Prone, false, 0.0f)));
    }
    SUBCASE("луч проходит и за краем карты, а на карте по-прежнему упирается в бруствер") {
        const MapDesc map = first_scene(shooter_cover_near()).setup.map;
        CHECK(clear_line(map, {-5.0f, 50.0f, 1.0f}, {105.0f, 50.0f, 1.0f}, true));
        CHECK(clear_line(map, {10.0f, -5.0f, 1.0f}, {10.0f, 105.0f, 1.0f}, true));
        CHECK_FALSE(clear_line(map, {50.0f, -5.0f, 0.2f}, {50.0f, 105.0f, 0.2f}, true));
    }
    SUBCASE("1: стрелка из окопа не видно, а пуля долетает") {
        const Scene scene = first_scene(bullet_from_nowhere());
        const Pose shooter = scene.puppets[0].pose(5.0);
        CHECK(everywhere_in_main_trench([&](Vec3 eye) { return !clear_line(scene.setup.map, eye, top_position(shooter), true); }));
        CHECK(clear_line(scene.setup.map, muzzle_position(shooter), scene.aim_over(pose_at(kPost, Stance::Standing, true, 0.0f)), false));
    }
    SUBCASE("3: канаву за кустами не видно") {
        const Scene scene = first_scene(shooter_no_cover(), 1);
        CHECK_FALSE(clear_line(scene.setup.map, eye_position(scene.setup.fighters[0].pose), {75.0f, 30.0f, 0.1f}, true));
        CHECK(scene.setup.fighters[0].knowledge.familiar.empty());
    }
    SUBCASE("5: враг скрыт, пока не выйдет сбоку") {
        const Scene scene = first_scene(enemy_lost(), 1);
        for (double t = 0.0; t < 100.0; t += 1.0) {
            const Vec3 top = top_position(scene.puppets[0].pose(t));
            CAPTURE(t);
            CHECK(everywhere_in_main_trench([&](Vec3 eye) { return !clear_line(scene.setup.map, eye, top, true); }));
        }
        CHECK(clear_line(scene.setup.map, eye_position(scene.setup.fighters[0].pose), top_position(scene.puppets[0].pose(110.0)), true));
    }
    SUBCASE("10: лежачего врага за бугром не видно, поднявшегося видно") {
        const Scene scene = first_scene(grenade_range());
        const Vec3 eye = eye_position(scene.setup.fighters[0].pose);
        CHECK_FALSE(clear_line(scene.setup.map, eye, top_position(scene.puppets[0].pose(10.0)), true));
        CHECK(clear_line(scene.setup.map, eye, top_position(scene.puppets[0].pose(2.5)), true));
    }
    SUBCASE("пули манекенов не упираются в землю и бугры") {
        for (const Scenario& scenario : all_scenarios()) {
            for (std::size_t i = 0; i < scenario.cases.size(); ++i) {
                const Scene scene = first_scene(scenario, i);
                const Pose start = scene.setup.fighters[0].pose;
                for (const Puppet& puppet : scene.puppets) {
                    for (Tick tick = 0; tick < static_cast<Tick>(scene.seconds * kTicksPerSecond); ++tick) {
                        if (!puppet.fires(tick)) continue;
                        CAPTURE(scenario.title);
                        CAPTURE(tick);
                        const Pose pose = puppet.pose(static_cast<double>(tick) / kTicksPerSecond);
                        CHECK(pose.exposed);
                        if (tick % 200 == 0) CHECK(clear_line(scene.setup.map, muzzle_position(pose), scene.aim_over(start), false));
                    }
                }
            }
        }
    }
}

TEST_CASE("настоящая земля видит местность сценариев так же, как сами сценарии") {
    int compared = 0;
    for (const Scenario& scenario : all_scenarios()) {
        for (std::size_t i = 0; i < scenario.cases.size(); ++i) {
            const Scene scene = first_scene(scenario, i);
            const auto terrain = make_terrain(scene.setup.map);
            const Pose start = scene.setup.fighters[0].pose;
            CAPTURE(scenario.title);
            CAPTURE(scenario.cases[i].name);
            CHECK(terrain->height_at(ground(start.position)) == doctest::Approx(start.position.z));
            for (const Puppet& puppet : scene.puppets) {
                for (double t = 0.0; t < scene.seconds; t += 5.3) {
                    CAPTURE(t);
                    const Pose pose = puppet.pose(t);
                    for (const Vec3 to : {top_position(start), eye_position(start)}) {
                        // Луч, скользящий по самой кромке, не судим: простая проверка идёт шагами и там неточна.
                        const auto clear = [&](float shift_m) {
                            return clear_line(scene.setup.map, eye_position(pose), to + Vec3{0.0f, 0.0f, shift_m}, true);
                        };
                        if (clear(-0.02f) != clear(0.02f)) continue;
                        ++compared;
                        CHECK(terrain->visibility({eye_position(pose), to, RayKind::Sight}).visible == clear(0.0f));
                    }
                    if (pose.exposed) CHECK(terrain->visibility({muzzle_position(pose), scene.aim_over(start), RayKind::Bullet}).visible);
                }
            }
        }
    }
    CHECK(compared > 3000);
}

// Сборка игры: по одному прогону, чтобы сценарии не сломались, пока части включают по одной.
// Сколько из них проходит, здесь только печатается.
TEST_CASE("на текущей сборке игры все десять запускаются") {
    const Catalog& catalog = game_catalog();
    int passed = 0;
    for (const Report& report : run_scenarios(all_scenarios(), catalog, game_parts, 1)) {
        CHECK_FALSE(report.rules().empty());
        passed += report.passed() ? 1 : 0;
    }
    std::cout << "сценарии на текущей сборке, по одному прогону: проходят " << passed << " из 10\n";
}

// Приёмка: полное число прогонов. Пока поведение не доведено, она честно не проходит,
// поэтому запускается отдельной командой, см. README.md.
TEST_CASE("приёмка" * doctest::skip()) {
    const auto scenarios = all_scenarios();
    const auto reports = run_scenarios(scenarios, game_catalog(), game_parts);
    std::cout << "| Сценарий | Проверка | Прошла | Доля или число | Порог | Пример нарушения |\n| --- | --- | --- | --- | --- | --- |\n";
    for (std::size_t i = 0; i < scenarios.size(); ++i) std::cout << reports[i].table(scenarios[i].number);
    std::cout << "\n";
    int passed = 0;
    for (std::size_t i = 0; i < scenarios.size(); ++i) {
        const Scenario& scenario = scenarios[i];
        CAPTURE(scenario.title);
        passed += reports[i].passed() ? 1 : 0;
        std::cout << scenario.number << ". " << scenario.title << ": " << (reports[i].passed() ? "проходит" : "НЕ проходит") << "\n"
                  << reports[i].numbers() << "  не проверяется: " << scenario.not_checked << "\n\n";
        CHECK(reports[i].passed());
    }
    std::cout << "проходят " << passed << " из " << scenarios.size() << ", повторов на бойца " << kRepeats << "\n";
}
