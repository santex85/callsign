#include <chrono>

#include "callsign/ballistics/ballistics.hpp"
#include "callsign/contracts/digest.hpp"
#include "yard.hpp"

using namespace yard;

namespace {

constexpr Vec3 kFar{50, 82, 0};
constexpr Action kFire{ActionKind::Shoot, kFar, {}};

struct Tally {
    int shots = 0, hits = 0, bursts = 0, longest = 0;
    float seconds = 0;
    float accuracy() const { return static_cast<float>(hits) / static_cast<float>(shots); }
};

// Стреляет очередь за очередью по неподвижному человеку, пули летят по-настоящему. Патроны не кончаются.
Tally shoot_at(const std::function<void(Yard&)>& prepare, int bursts = 400, Stance stance = Stance::Crouching,
               float distance = 62.0f, std::optional<Stance> seen = Stance::Crouching) {
    const Vec3 place{50, 20 + distance, 0};
    static const ParameterTable table =
        make_data()->load_parameters(std::filesystem::path(CALLSIGN_DATA_DIR) / "ballistics" / "numbers.toml");
    Yard y;
    const auto flight = make_ballistics(*y.terrain, catalog(), table);
    prepare(y);
    Body enemy;
    enemy.id = {1};
    enemy.pose = {place, -kNorth, stance, false};
    Tally tally;
    for (; tally.bursts < bursts; ++tally.bursts) {
        const std::size_t before = y.launches.size();
        tally.seconds += y.run({ActionKind::Shoot, place, {}, seen});
        REQUIRE(y.progress.phase == ActionPhase::Done);
        tally.longest = std::max(tally.longest, static_cast<int>(y.launches.size() - before));
        y.body.loadout.rounds_loaded = 30;
    }
    tally.shots = static_cast<int>(y.launches.size());

    const std::vector<Body> bodies{y.body, enemy};
    SpatialIndex nearby;
    nearby.rebuild(bodies, 10.0f);
    Projectiles flying;
    std::vector<Launch> all;
    for (const auto& [tick, launch] : y.launches) all.push_back(launch);
    for (Tick tick = 1; tick < 20; ++tick) {
        BallisticsResult r = flight->advance({{tick, 20}, RandomSource(1, tick), {bodies, nearby, {}}, flying, all});
        all.clear();
        flying = std::move(r.projectiles);
        for (const Event& e : r.events) tally.hits += std::holds_alternative<Hit>(e.body) ? 1 : 0;
    }
    return tally;
}

}  // namespace

TEST_CASE("очередь: прицелился, выстрелил, патронов меньше, остался на виду") {
    Yard y(trench_map());
    y.body.pose.position = kPost;
    const float took = y.run(kFire);
    CHECK(y.progress.phase == ActionPhase::Done);
    REQUIRE_FALSE(y.launches.empty());
    CHECK(y.body.loadout.rounds_loaded == 30 - static_cast<int>(y.launches.size()));
    CHECK(y.launches[0].first > 20);  // не раньше чем через секунду
    CHECK(took < 5.0f);
    CHECK(y.body.pose.exposed);  // из окопа иначе не видно
    CHECK(y.launches[0].second.muzzle.z == doctest::Approx(-1.1f + 1.68f));
    CHECK(y.launches[0].second.aim_point.x == kFar.x);
    CHECK(y.launches[0].second.weapon == y.body.loadout.weapon);
}

TEST_CASE("поднимается ровно настолько, насколько нужно") {
    const auto pose_after = [](const MapDesc& map, Pose pose) {
        Yard y(map);
        y.body.pose = pose;
        y.run(kFire);
        CHECK(y.progress.phase == ActionPhase::Done);
        return y.body.pose;
    };
    // В чистом поле лежит, как лежал.
    CHECK(pose_after(make_flat_map(100, 100), {{50, 20, 0}, kNorth, Stance::Prone, false}).stance == Stance::Prone);
    // Из окопа, лёжа на дне, встаёт во весь рост.
    const Pose up = pose_after(trench_map(), {kPost, kNorth, Stance::Prone, false});
    CHECK(up.stance == Stance::Standing);
    CHECK(up.exposed);
}

TEST_CASE("целится выше края, за которым прячется враг. Не достать: не удалось, патроны целы") {
    MapDesc map = make_flat_map(100, 100);
    map.obstacles.push_back({{40, 80, 0}, {60, 81, 1}, Material::Soil});
    Yard low(map);
    low.run(kFire);
    REQUIRE_FALSE(low.launches.empty());
    CHECK(low.launches[0].second.aim_point.z > 1.0f);
    CHECK(low.launches[0].second.aim_point.z < 1.3f);

    map.obstacles[0].max.z = 4;
    Yard high(map);
    CHECK(high.run(kFire) < 0.1f);
    CHECK(high.progress.phase == ActionPhase::Failed);
    CHECK(high.body.loadout.rounds_loaded == 30);
}

TEST_CASE("патроны кончаются: пустой магазин сам не наполняется") {
    Yard y;
    y.body.loadout.rounds_spare = 0;
    int bursts = 0;
    for (; bursts < 100; ++bursts) {
        y.run(kFire);
        if (y.progress.phase == ActionPhase::Failed) break;
    }
    CHECK(y.launches.size() == 30);
    CHECK(y.body.loadout.rounds_loaded == 0);
    CHECK(bursts < 31);
}

TEST_CASE("прервали до выстрела: выстрела нет. Тот же приказ прицеливание не сбивает") {
    Yard y;
    y.order(kFire);
    y.wait_for(0.5f);
    y.order({ActionKind::Wait, {}, {}});
    y.wait_for(5);
    CHECK(y.launches.empty());

    // Под огнём решают пять раз в секунду. Прицеливание дольше, но боец всё же стреляет.
    for (int i = 0; i < 20 && y.launches.empty(); ++i) {
        y.order({ActionKind::Shoot, kFar + Vec3{0.1f * static_cast<float>(i % 3), 0, 0}, {}});
        y.wait_for(0.2f);
    }
    CHECK_FALSE(y.launches.empty());
}

TEST_CASE("темп огня: в тишине не больше боевой скорострельности, под огнём реже") {
    const Tally calm = shoot_at([](Yard&) {});
    const float per_minute = 60.0f * static_cast<float>(calm.shots) / calm.seconds;
    CHECK(per_minute > 85.0f);
    CHECK(per_minute < 105.0f);
    CHECK(static_cast<float>(calm.shots) / static_cast<float>(calm.bursts) == doctest::Approx(3.0f).epsilon(0.12));
    CHECK(calm.longest <= 8);
    const Tally pressed = shoot_at([](Yard& y) { y.state.suppression = 1.0f; });
    CHECK(60.0f * static_cast<float>(pressed.shots) / pressed.seconds < 0.8f * per_minute);
}

TEST_CASE("внутри очереди выстрелы идут с темпом автомата") {
    Yard y;
    y.character.discipline = 0.0f;
    y.state.fear = 1.0f;
    Tick previous = 0;
    int pairs = 0;
    for (int i = 0; i < 50; ++i) {
        y.launches.clear();
        y.body.loadout.rounds_loaded = 30;
        y.run(kFire);
        previous = 0;
        for (const auto& [tick, launch] : y.launches) {
            if (previous) {
                CHECK(tick - previous == 2);  // 600 в минуту это раз в 0,1 с
                ++pairs;
            }
            previous = tick;
        }
    }
    CHECK(pairs > 50);
}

TEST_CASE("дисциплина и последние магазины укорачивают очередь") {
    const auto mean = [](float discipline, int spare) {
        const Tally t = shoot_at([&](Yard& y) {
            y.character.discipline = discipline;
            y.body.loadout.rounds_spare = spare;
        });
        return static_cast<float>(t.shots) / static_cast<float>(t.bursts);
    };
    CHECK(mean(1.0f, 200) < 0.8f * mean(0.0f, 200));
    CHECK(mean(0.5f, 10) < 0.7f * mean(0.5f, 200));
}

TEST_CASE("одиночными из СВД: один выстрел за раз") {
    const Tally t = shoot_at([](Yard& y) { y.body.loadout.weapon = weapon("СВД"); }, 50);
    CHECK(t.shots == 50);
}

TEST_CASE("меткость: подавление, страх, рана и опыт меняют её, бессонница почти нет") {
    const auto accuracy = [](const std::function<void(FighterState&)>& change) {
        return shoot_at([&](Yard& y) { change(y.state); }).accuracy();
    };
    const float calm = accuracy([](FighterState&) {});
    const float pressed = accuracy([](FighterState& s) { s.suppression = 1.0f; });
    const float wounded = accuracy([](FighterState& s) { s.wounds = {{BodyRegion::Arm, 0.15f, 0.15f}}; });
    const float tired = accuracy([](FighterState& s) { s.fatigue = 1.0f; s.hours_awake = 90.0f; });
    const float novice = accuracy([](FighterState& s) { s.experience = 0.0f; });
    const float veteran = accuracy([](FighterState& s) { s.experience = 1.0f; });
    MESSAGE("доля попаданий на 62 м: спокойный " << calm << ", подавленный " << pressed << ", с лёгкой раной руки " << wounded
                                                 << ", без сна " << tired << ", новичок " << novice << ", опытный " << veteran);
    CHECK(calm > 0.2f);
    CHECK(calm < 0.7f);
    CHECK(pressed < calm / 3);
    CHECK(wounded < calm);
    CHECK(tired > 0.85f * calm);
    CHECK(novice < veteran);
}

TEST_CASE("вблизи по лежащему точный стрелок попадает чаще неточного, знает он его позу или нет") {
    for (const float distance : {5.0f, 10.0f, 20.0f}) {
        for (const std::optional<Stance> seen : {std::optional<Stance>{}, std::optional<Stance>{Stance::Prone}}) {
            const auto accuracy = [&](float experience, float suppression) {
                return shoot_at([&](Yard& y) { y.state.experience = experience; y.state.suppression = suppression; }, 200, Stance::Prone,
                                distance, seen).accuracy();
            };
            CAPTURE(distance);
            CAPTURE(seen.has_value());
            const float veteran = accuracy(1, 0), average = accuracy(0.5f, 0), pressed = accuracy(0.5f, 1);
            CHECK(veteran > 0.5f);
            CHECK(veteran >= average - 0.03f);
            CHECK(average > pressed);
        }
    }
}

TEST_CASE("целится в середину того силуэта, который видел") {
    const auto height = [](std::optional<Stance> seen) {
        Yard y;
        y.run({ActionKind::Shoot, {50, 40, 0}, {}, seen});
        REQUIRE_FALSE(y.launches.empty());
        return y.launches[0].second.aim_point.z;
    };
    CHECK(height(Stance::Standing) == doctest::Approx(0.815f));
    CHECK(height(Stance::Crouching) == doctest::Approx(0.49f));
    CHECK(height(Stance::Prone) == doctest::Approx(0.14f));
    CHECK(height(std::nullopt) < catalog().body.at(Stance::Prone, false).top_m);
}

TEST_CASE("не довернулся: не стреляет, даже если прицелился раньше, чем цель ушла за спину") {
    Yard y;
    y.order({ActionKind::Shoot, {50, 20.9f, 0}, {}});
    y.wait_for(1.5f);
    REQUIRE(y.launches.empty());
    y.order({ActionKind::Shoot, {50, 19.1f, 0}, {}});
    while (y.progress.phase == ActionPhase::Running) {
        const std::size_t before = y.launches.size();
        y.step();
        if (y.launches.size() > before) CHECK(std::sin(y.body.pose.facing_rad) < -0.99f);
    }
    CHECK_FALSE(y.launches.empty());

    // Обычный приказ спиной к врагу: пока поворачивается, не целится.
    const auto first_shot = [](float facing) {
        Yard shooter;
        shooter.body.pose.facing_rad = facing;
        shooter.run(kFire);
        return shooter.launches.at(0).first;
    };
    CHECK(first_shot(-kNorth) >= first_shot(kNorth) + 8);  // полоборота при 6 рад/с это 0,52 с
}

TEST_CASE("сто на сто: повторяется до бита, время шага печатается") {
    const MapDesc map = make_data()->load_map(std::filesystem::path(CALLSIGN_DATA_DIR) / "maps" / "prototype.toml");
    const auto terrain = make_terrain(map);
    const Guide guide;
    const auto actions = make_actions(*terrain, guide, catalog(), numbers());
    constexpr int ticks = 20 * 60;
    double mean_ms = 1e9, worst_ms = 1e9;
    std::size_t shots = 0;
    const auto battle = [&] {
        Random place(7, 1);
        std::vector<Body> bodies(200);
        std::vector<ActionProgress> progress(bodies.size());
        FighterState state;
        state.suppression = 0.5f;
        state.wounds = {{BodyRegion::Arm, 0.2f, 0.2f}};
        for (std::uint32_t i = 0; i < bodies.size(); ++i) {
            bodies[i].id = {i};
            const Vec2 at{place.between(2, 98), i < 100 ? place.between(2, 45) : place.between(55, 98)};
            bodies[i].pose = {{at.x, at.y, terrain->height_at(at)}, 0, static_cast<Stance>(i % 3), false};
            bodies[i].loadout = {weapon("АК-74"), 30, 600, weapon("РГД-5"), 100, 100};
        }
        Digest digest;
        shots = 0;
        double total = 0, worst = 0;
        for (Tick tick = 1; tick <= ticks; ++tick) {
            const RandomSource random(7, tick);
            const auto start = std::chrono::steady_clock::now();
            for (std::uint32_t i = 0; i < bodies.size(); ++i) {
                ActionProgress& p = progress[i];
                if (p.phase != ActionPhase::Running) {
                    const Vec3 enemy = bodies[(i + 100) % 200].pose.position;
                    const Vec3 near = bodies[i].pose.position + Vec3{place.between(-8, 8), place.between(-8, 8), 0};
                    const std::uint32_t choice = place.next() % 8;
                    const ActionKind kind = choice < 4 ? ActionKind::Shoot : static_cast<ActionKind>(choice - 3 + (choice > 6 ? 2 : 0));
                    p = {{bodies[i].loadout.rounds_loaded == 0 ? ActionKind::Reload : kind,
                          kind == ActionKind::MoveTo ? near : enemy, static_cast<Stance>(place.next() % 3)},
                         ActionPhase::Running, 0, {}, 0};
                }
                ActionResult r = actions->advance({{tick, 20}, random.stream(RandomUse::Actions, bodies[i].id), bodies[i], {}, state, p});
                bodies[i].pose = r.pose;
                bodies[i].loadout = r.loadout;
                p = std::move(r.progress);
                shots += r.launches.size();
                digest.all(r.events);
                for (const Launch& l : r.launches) digest.all(l.muzzle, l.aim_point, l.aim_error_rad);
            }
            const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
            total += ms;
            worst = std::max(worst, ms);
        }
        digest.all(bodies, progress);
        mean_ms = std::min(mean_ms, total / ticks);
        worst_ms = std::min(worst_ms, worst);
        return digest.value();
    };
    const std::uint64_t first = battle();
    CHECK(battle() == first);
    CHECK(shots > 1000);
    MESSAGE("действия, 100 на 100, 60 секунд боя, " << shots << " выстрелов, без поиска пути: шаг в среднем " << mean_ms << " мс, самый долгий "
                                                    << worst_ms << " мс, на шаг отведено 50 мс");
}

TEST_CASE("велено столько пуль: ровно столько и выпускает, но не больше, чем в магазине") {
    for (const auto [wanted, loaded, fired] : {std::array{1, 30, 1}, std::array{4, 30, 4}, std::array{4, 2, 2}}) {
        for (std::uint64_t seed = 1; seed <= 20; ++seed) {
            Yard y(trench_map());
            y.seed = seed;
            y.body.pose.position = kPost;
            y.body.loadout.rounds_loaded = loaded;
            Action fire = kFire;
            fire.rounds = static_cast<std::uint32_t>(wanted);
            y.run(fire);
            CHECK(y.progress.phase == ActionPhase::Done);
            CHECK(static_cast<int>(y.launches.size()) == fired);
        }
    }
}
