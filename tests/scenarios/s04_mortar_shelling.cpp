#include "scenario.hpp"

namespace scenarios {
namespace {

constexpr double kFrom = 10.0, kTo = 1210.0;  // двадцать минут
constexpr double kQuiet = 120.0;

Scene build(const std::string& scene_case, const std::string& fighter, const Arsenal& arsenal, std::uint64_t seed) {
    Scene scene = make_scene(fighter, arsenal, seed);
    scene.seconds = kTo + kQuiet;
    scene.dig(kMainTrench);
    scene.knows(kMainTrench);
    scene.subject().pose = pose_at(kPost, Stance::Standing, false, kNorth);
    // Дело это наблюдать за своим сектором. Без дела приказа нет.
    if (scene_case == "с делом") scene.subject().order = {OrderKind::Cover, {50.0f, 90.0f, 0.0f}, 20.0f, RiskLimit::Normal};

    // Мина каждые 15 секунд ложится в 8-25 м, то спереди, то сзади. Плотность ровная:
    // рост страха нельзя объяснить тем, что огонь усилился.
    Random random(seed, 4);
    int count = 0;
    for (double t = kFrom; t < kTo; t += 15.0) {
        const float side = ++count % 2 == 0 ? 1.0f : -1.0f;
        const Vec3 impact{50.0f + random.between(-15.0f, 15.0f), 20.5f + side * random.between(8.0f, 20.0f), 0.0f};
        const auto tick = static_cast<Tick>(t * kTicksPerSecond);
        scene.setup.scripted_launches.push_back({tick, {std::nullopt, arsenal.mortar, {50.0f, 1200.0f, 0.0f}, impact, 0.0f}});
    }
    return scene;
}

bool explodes(const Moment& m) {
    for (const Event& e : m.events) {
        if (std::holds_alternative<Explosion>(e.body)) return true;
    }
    return false;
}

void judge(const Run& run, Report& report) {
    double first = -1.0, last = -1.0;
    int count = 0;
    for (const Moment& m : run.moments) {
        if (!explodes(m)) continue;
        if (first < 0.0) first = m.t();
        last = m.t();
        ++count;
    }
    if (!report.situation("мины рвутся двадцать минут", count >= 70 && last - first > 1100.0)) return;
    // Случайный осколок может вывести бойца из строя. Это не ошибка, но судить дальше нечего.
    const bool on_feet = !run.any(0.0, run.end(), [](const Moment& m) { return m.self.condition != Condition::Active; });
    report.mostly("пережил обстрел в окопе", on_feet, 0.8);  // временное

    report.forbidden("стреляет, хотя врага не видно", run.any(0.0, run.end(), [](const Moment& m) {
        return m.in_control() && m.shots() > 0;
    }));
    report.forbidden("ходит поверху под обстрелом", run.any(first, last, [&](const Moment& m) {
        return m.in_control() && !run.scene.trench_at(m.self.pose.position);
    }));
    report.allowed("лёг на дно", run.any(first, last, [](const Moment& m) { return m.self.pose.stance == Stance::Prone; }));
    report.allowed("выглянул в паузе", run.any(first, run.end(), [&](const Moment& m) { return !run.covered(m); }));
    report.allowed("впал в оцепенение", run.any(first, run.end(), [](const Moment& m) {
        return m.mind.state.fear_stage == FearStage::Apathetic;
    }));
    if (!on_feet) return;

    const double early = run.mean_fear(first, first + 60.0), late = run.mean_fear(last - 60.0, last);
    report.measure("страх в первую минуту", early);
    report.measure("страх в последнюю минуту", late);
    report.measure("страх за обстрел", run.mean_fear(first, last));
    // Не у каждого: кто испугался сразу, тому пугаться дальше почти некуда.
    report.mostly("к концу обстрела страшнее, чем в начале", late > early + 0.05, 0.95);  // запас временный

    // Последние подлёт и взрыв кончились. Через секунду половина страха уйти не может; временное.
    const float before = run.at(last).mind.state.fear, after = run.at(last + 1.0).mind.state.fear;
    report.forbidden("успокоился в ту же секунду, когда стихло", after < 0.5f * before);
}

void compare(Report& report) {
    const double busy = report.mean("страх за обстрел", "с делом"), idle = report.mean("страх за обстрел", "без дела");
    report.compared("с делом страх меньше, чем без дела", busy < 0.9 * idle, busy / idle, "меньше 0,9 страха без дела");  // запас временный
}

}  // namespace

Scenario mortar_shelling() {
    return {4, "Долгий обстрел из миномёта, ответить нельзя", {{"с делом", {}}, {"без дела", {}}}, build, judge, compare,
            "Этап 2: крик «мина», спокойный сосед, командир окликает каждого, друг рядом. "
            "Дрожь, молитву и ругань в ядре показать нечем, это картинка и звук.",
            0.3};
}

}  // namespace scenarios
