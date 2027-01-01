#include <algorithm>
#include <cmath>
#include <limits>

#include "scenario.hpp"

namespace scenarios {
namespace {

constexpr int kMagazine = 30;
constexpr int kStart = 4 * kMagazine;
constexpr int kLongBurst = 10;      // треть магазина одной очередью; временное
constexpr double kWindow = 20.0;    // по скольким секундам считаем темп; временное

// Прижатым бойца держит одна пуля каждые 2-5 секунд (Сторр). Здесь он должен стрелять сам, поэтому огонь взят на редком краю:
// в среднем пуля в пять секунд, то есть очередь из трёх пуль раз в пятнадцать. Какой темп обычен для боя, не нашли; временное.
constexpr double kBurstEvery = 15.0;

// За десять минут успевали не все, кто стреляет охотно.
constexpr double kSeconds = 900.0;

// Кремень и Малёк сами стреляют редко, такой у них характер: могут не дойти до последнего магазина, и это не ошибка.
bool shoots_rarely(const std::string& fighter) { return fighter == "Кремень" || fighter == "Малёк"; }

int ammo(const Moment& m) { return m.self.loadout.rounds_loaded + m.self.loadout.rounds_spare; }

Scene build(const std::string&, const std::string& fighter, const Arsenal& arsenal, std::uint64_t seed) {
    Scene scene = make_scene(fighter, arsenal, seed);
    scene.seconds = kSeconds;
    scene.dig(kMainTrench);
    scene.knows(kMainTrench);
    scene.subject().pose = pose_at(kPost, Stance::Standing, true, kNorth);
    scene.subject().order = {OrderKind::Hold, kPost, 5.0f, RiskLimit::Normal};
    // Начинаем с четырёх магазинов: чтобы увидеть, что стал беречь, надо видеть, как стрелял до этого.
    scene.subject().loadout.rounds_loaded = kMagazine;
    scene.subject().loadout.rounds_spare = kStart - kMagazine;
    // Восемь манекенов поднимаются по очереди: целей всегда поровну, и темп огня меняется не из-за них.
    // Стреляют тоже по очереди, в таком порядке, чтобы стрелок в свой черёд был поднят.
    constexpr int turn[8] = {0, 2, 1, 3, 4, 6, 5, 7};
    for (int i = 0; i < 8; ++i) {
        const double shift = i % 2 == 0 ? 0.0 : 6.0;
        scene.add_puppet({[=](double t) {
            const bool up = std::fmod(t + shift, 12.0) < 6.0;
            return pose_at({32.0f + 5.0f * static_cast<float>(i), 90.0f, 0.0f}, up ? Stance::Crouching : Stance::Prone, up, kSouth);
        }, bursts(2.0, kSeconds, 8 * kBurstEvery, turn[i] * kBurstEvery)});
    }
    return scene;
}

int longest_burst(const Run& run, double from) {
    int best = 0, current = 0;
    double previous = -1.0;
    for (const Moment& m : run.moments) {
        if (m.t() < from || m.shots() == 0 || !m.in_control()) continue;
        current = (m.t() - previous < 0.16 ? current : 0) + m.shots();
        previous = m.t();
        best = std::max(best, current);
    }
    return best;
}

// С какого остатка боец стал беречь патроны. Делим бой на «до» и «после» там, где два постоянных темпа описывают его
// правдоподобнее всего (перелом потока Пуассона), и требуем, чтобы темп упал хотя бы вдвое. Случайная пауза, например на
// перезарядку, за перелом не сходит: после неё боец стреляет как прежде. Ноль: так и не стал беречь.
int left_when_thrifty(const Run& run, double opened, double end) {
    const int total = run.shots(opened, end);
    int fired = 0, left = 0;
    double best = -std::numeric_limits<double>::infinity();
    for (const Moment& m : run.moments) {
        if (m.t() < opened || m.t() > end - kWindow) continue;
        fired += m.shots();
        if (m.t() < opened + kWindow) continue;
        const int rest = total - fired;
        const double before = fired / (m.t() - opened), after = rest / (end - m.t());
        if (after > before / 2) continue;
        const double fit = fired * std::log(before) + (rest > 0 ? rest * std::log(after) : 0.0);
        if (fit <= best) continue;
        best = fit;
        left = ammo(m);
    }
    return left;
}

void judge(const Run& run, Report& report) {
    const auto opened = run.first(0.0, [](const Moment& m) { return m.shots() > 0; });
    if (!report.situation("вступил в бой", opened.has_value())) return;
    const auto last_magazine = run.first(0.0, [](const Moment& m) { return ammo(m) <= kMagazine; });
    const bool reached = last_magazine && *last_magazine < run.end() - kWindow;
    if (shoots_rarely(run.fighter)) report.allowed("дошёл до последнего магазина тот, кто стреляет редко", reached);
    else report.mostly("дошёл до последнего магазина", reached, 0.8);
    if (!reached) return;

    const auto thrifty_zone = run.first(0.0, [](const Moment& m) { return ammo(m) <= 2 * kMagazine; });
    const auto empty = run.first(0.0, [](const Moment& m) { return ammo(m) == 0; });
    const auto per_minute = [&](double from, double to) { return 60.0 * run.shots(from, to) / std::max(to - from, 1.0); };
    const double before = per_minute(*opened, *thrifty_zone);
    const double at_last = per_minute(*last_magazine, empty.value_or(run.end()));
    report.measure("выстрелов в минуту, пока патронов много", before);
    report.measure("выстрелов в минуту, последний магазин", at_last);
    report.required("на последнем магазине стреляет реже", at_last < 0.8 * before);  // запас временный
    report.forbidden("бьёт длинной очередью на последнем магазине", longest_burst(run, *last_magazine) >= kLongBurst);

    report.measure("остаток, когда стал беречь", left_when_thrifty(run, *opened, empty.value_or(run.end())));
    report.allowed("остался без патронов", empty.has_value());
}

void compare(Report& report) {
    const char* saving = "остаток, когда стал беречь";
    const double late = report.mean(saving, "", "Спичка"), early = report.mean(saving, "", "Мастер");
    report.compared("Спичка начинает беречь патроны позже Мастера", late + 5.0 < early, early - late, "разница больше 5 патронов");  // запас временный
    // Ориентир описания: с последних двух магазинов. Это прикидка, поэтому границы в магазин шириной; временное.
    const double left = report.mean(saving);
    report.compared("беречь начинают примерно с двух магазинов (30-90 патронов)", left >= kMagazine && left <= 3 * kMagazine, left,
                    "30-90 патронов");
}

}  // namespace

Scenario ammo_running_out() {
    return {6, "Кончаются патроны", {{"день", {}}}, build, judge, compare,
            "Этап 2: крик о патронах, взять или отдать патроны, просьба отойти, незнание чужого запаса. "
            "Поэтому «молча остаться с пустым автоматом» здесь только считается."};
}

}  // namespace scenarios
