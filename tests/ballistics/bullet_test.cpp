#include <cmath>

#include "range.hpp"

using namespace range;

TEST_CASE("пуля попадает туда, куда целились, и летит столько, сколько положено") {
    Range field;
    const FighterId shooter = field.add({5, 50, 0}, Stance::Standing, true, kToEast);
    const FighterId target = field.add({95, 50, 0});
    field.fire({shooter, weapon("АК-74"), {5, 50, 1.4f}, {95, 50, 1.0f}});

    const auto shots = field.all<ShotFired>();
    REQUIRE(shots.size() == 1);
    CHECK(shots[0].first == 1);
    CHECK(field.sounds(SoundKind::Shot).size() == 1);
    const auto hits = field.all<Hit>();
    REQUIRE(hits.size() == 1);
    CHECK(hits[0].first == 3);  // 89,75 м при 44 м за шаг
    CHECK(hits[0].second.target == target);
    CHECK(hits[0].second.wound.region == BodyRegion::Torso);
    CHECK(hits[0].second.wound.severity > 0.0f);
    CHECK(hits[0].second.travel_direction.x > 0.99f);
    CHECK(field.all<NearMiss>().empty());  // кого ранило, того пуля не миновала
    for (const Stamped& each : field.events) CHECK(each.event.cause == shooter);
}

TEST_CASE("место попадания определяет рану") {
    const auto region = [](Vec3 aim, Stance stance, float facing) {
        Range field;
        field.add({50, 50, 0}, stance, false, facing);
        field.fire({std::nullopt, weapon("СВД"), {20, 50, 1.2f}, aim});
        const auto hits = field.all<Hit>();
        REQUIRE(hits.size() == 1);
        return hits[0].second.wound.region;
    };
    CHECK(region({50, 50, 1.5f}, Stance::Standing, kToWest) == BodyRegion::Head);
    CHECK(region({50, 50, 1.0f}, Stance::Standing, kToWest) == BodyRegion::Torso);
    CHECK(region({50, 50.2f, 1.0f}, Stance::Standing, kToWest) == BodyRegion::Arm);
    CHECK(region({50, 50, 0.3f}, Stance::Standing, kToWest) == BodyRegion::Leg);
    CHECK(region({50, 50, 1.0f}, Stance::Standing, 1.5707963f) == BodyRegion::Torso);  // сбоку
    CHECK(region({49.3f, 50, 0.2f}, Stance::Prone, kToWest) == BodyRegion::Head);      // лежит головой к стрелку
    CHECK(region({50.0f, 49.5f, 0.1f}, Stance::Prone, 1.5707963f) == BodyRegion::Leg);  // лежит поперёк
}

TEST_CASE("пролёт рядом: одно событие с местом, временем и расстоянием, где бы боец ни стоял") {
    for (float x = 10.0f; x < 95.0f; x += 0.37f) {
        CAPTURE(x);
        Range field;
        const FighterId near = field.add({x, 51, 0});
        field.add({x, 60, 0});  // в девяти метрах пуля уже не опасна
        field.fire({std::nullopt, weapon("АК-74"), {2, 50, 1.4f}, {99, 50, 1.4f}});
        const auto misses = field.all<NearMiss>();
        REQUIRE(misses.size() == 1);
        CHECK(misses[0].second.target == near);
        CHECK(misses[0].second.distance_m == doctest::Approx(0.75).epsilon(0.01));  // метр минус полширины тела
        CHECK(std::abs(misses[0].second.closest_point.x - x) < 0.3f);
        CHECK(misses[0].second.travel_direction.x > 0.99f);
        CHECK(misses[0].first == 1 + static_cast<Tick>((x - 2.0f) / 44.0f));
        CHECK(field.all<Hit>().empty());
        CHECK(field.sounds(SoundKind::BulletCrack).size() == 1);  // оба в пределах слышимости одного щелчка
    }
}

TEST_CASE("за спиной у стрелка пуля не пролетает") {
    Range field;
    field.add({48, 50.5f, 0});
    field.fire({std::nullopt, weapon("АК-74"), {50, 50, 1.4f}, {90, 50, 1.4f}});
    CHECK(field.all<NearMiss>().empty());
    CHECK(field.sounds(SoundKind::BulletCrack).empty());
}

TEST_CASE("бруствер и окоп защищают от пули, пока боец не поднялся") {
    const auto shoot = [](bool exposed, float aim_z) {
        Range field(trench_map());
        field.add({49.5f, 50, -1.1f}, Stance::Standing, exposed);
        field.fire({std::nullopt, weapon("АК-74"), {5, 50, 1.0f}, {49.5f, 50, aim_z}});
        return field;
    };
    for (float z = -1.0f; z < 0.5f; z += 0.1f) CHECK(shoot(false, z).all<Hit>().empty());
    CHECK(shoot(false, 0.0f).all<NearMiss>().size() == 1);  // пуля ударила в бруствер в полуметре
    const auto hits = shoot(true, 0.65f).all<Hit>();
    REQUIRE(hits.size() == 1);
    CHECK(hits[0].second.wound.region == BodyRegion::Head);
}

TEST_CASE("листва пулю не держит, дерево держит") {
    for (const Material material : {Material::Foliage, Material::Wood}) {
        MapDesc map = make_flat_map(100, 100);
        map.obstacles.push_back({{30, 45, 0}, {31, 55, 2}, material});
        Range field(map);
        field.add({60, 50, 0});
        field.fire({std::nullopt, weapon("АК-74"), {5, 50, 1.2f}, {60, 50, 1.2f}});
        CHECK(field.all<Hit>().size() == (material == Material::Foliage ? 1u : 0u));
    }
}

TEST_CASE("пуля останавливается в первом живом теле, мёртвых не считает") {
    Range field;
    field.add({40, 50, 0});
    const FighterId second = field.add({50, 50, 0});
    field.add({60, 50, 0});
    field.bodies[0].condition = Condition::Dead;
    field.fire({std::nullopt, weapon("ПКМ"), {5, 50, 1.2f}, {60, 50, 1.2f}});
    const auto hits = field.all<Hit>();
    REQUIRE(hits.size() == 1);
    CHECK(hits[0].second.target == second);
    CHECK(field.all<NearMiss>().empty());
}

TEST_CASE("одна модель для всех: от стороны боя ничего не зависит") {
    const auto fight = [](Side shooter, Side target) {
        Range field(make_flat_map(100, 100), catalog());
        field.add({5, 50, 0}, Stance::Standing, true, kToEast, shooter);
        field.add({60, 50, 0}, Stance::Crouching, false, kToWest, target);
        for (int i = 0; i < 50; ++i) field.fire({FighterId{0}, weapon("АК-74"), {5, 50, 1.4f}, {60, 50, 0.5f}, 0.005f});
        field.fire({FighterId{0}, weapon("Ф-1"), {5, 50, 1.4f}, {35, 50, 0}, 0.005f});
        return field.digest();
    };
    CHECK(fight(Side::Ours, Side::Theirs) == fight(Side::Theirs, Side::Ours));
    CHECK(fight(Side::Ours, Side::Theirs) == fight(Side::Ours, Side::Ours));
}

TEST_CASE("разброс складывается из оружия и ошибки стрелка") {
    const auto spread = [](float aim_error) {
        Range field(make_flat_map(100, 100), catalog());
        const int count = 4000;
        double y2 = 0.0, z2 = 0.0;
        for (int i = 0; i < count; ++i) {
            field.step({{std::nullopt, weapon("АК-74"), {5, 50, 50}, {95, 50, 50}, aim_error}});
            const Vec3 v = field.projectiles.flying.back().velocity * (1.0f / 880.0f);
            y2 += v.y * v.y;
            z2 += v.z * v.z;
        }
        return std::pair{1000.0 * std::sqrt(y2 / count), 1000.0 * std::sqrt(z2 / count)};
    };
    const auto weapon_only = spread(0.0f), with_shooter = spread(0.01f);
    CHECK(weapon_only.first == doctest::Approx(number("АК-74", "spread_mrad")).epsilon(0.05));
    CHECK(weapon_only.second == doctest::Approx(number("АК-74", "spread_mrad")).epsilon(0.08));
    CHECK(with_shooter.first == doctest::Approx(10.05).epsilon(0.05));
    CHECK(with_shooter.second == doctest::Approx(10.05).epsilon(0.05));
}
