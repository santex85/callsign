#include <cmath>
#include <map>

#include "range.hpp"

using namespace range;

namespace {

const Vec3 kMortar{50, 1200, 0};

// Доля из count мин, ранивших единственного бойца.
double wounded_share(const MapDesc& map, Vec3 place, Stance stance, Vec3 impact, int count = 400) {
    Range field(map);
    field.add(place, stance, false, std::atan2(impact.y - place.y, impact.x - place.x));
    int wounded = 0;
    for (int i = 0; i < count; ++i) {
        field.events.clear();
        field.fire({std::nullopt, weapon("82-мм миномёт"), kMortar, impact});
        wounded += field.all<Hit>().empty() ? 0 : 1;
    }
    return static_cast<double>(wounded) / count;
}

}  // namespace

TEST_CASE("мина падает, куда навели, и за две секунды слышно подлёт") {
    Range field;
    const FighterId near = field.add({50, 60, 0}, Stance::Prone);
    field.fire({std::nullopt, weapon("82-мм миномёт"), kMortar, {50, 20, 0}});
    const auto bursts = field.all<Explosion>();
    REQUIRE(bursts.size() == 1);
    CHECK(length(bursts[0].second.position - Vec3{50, 20, 0}) < 0.3f);
    // v² = g·1180 / sin 130°, v = 122,9 м/с, полёт 2·v·sin 65° / g = 22,7 с
    CHECK(static_cast<double>(bursts[0].first) / 20.0 == doctest::Approx(22.7).epsilon(0.01));
    const auto incoming = field.sounds(SoundKind::Incoming);
    REQUIRE(incoming.size() == 1);
    CHECK(static_cast<double>(bursts[0].first - incoming[0].first) / 20.0 == doctest::Approx(2.0).epsilon(0.05));
    CHECK(field.sounds(SoundKind::Explosion).size() == 1);
    CHECK(field.all<ShotFired>().empty());
    // Взрыв в сорока метрах дошёл до бойца раной или близким разрывом, но не тем и другим.
    const auto misses = field.all<NearMiss>();
    CHECK(misses.size() + (field.all<Hit>().empty() ? 0 : 1) == 1);
    if (!misses.empty()) CHECK(misses[0].second.target == near);
}

TEST_CASE("слышимый подлёт и предупреждение в таблице угроз это одно число") {
    for (const ThreatType& threat : catalog().threats) {
        if (threat.name != "Мины и артиллерия") continue;
        CHECK(number("82-мм миномёт", "incoming_sound_s") == threat.numbers.at("warning_time_s").value);
        return;
    }
    FAIL("нет угрозы от мин");
}

TEST_CASE("мина за краем карты тоже рвётся, а дальше предела не летит") {
    Range field;
    field.fire({std::nullopt, weapon("82-мм миномёт"), kMortar, {50, 150, 0}});
    field.fire({std::nullopt, weapon("82-мм миномёт"), {50, 9000, 0}, {50, 20, 0}});
    const auto bursts = field.all<Explosion>();
    REQUIRE(bursts.size() == 2);
    CHECK(bursts[0].second.position.y == doctest::Approx(150).epsilon(0.01));
    CHECK(9000.0f - bursts[1].second.position.y == doctest::Approx(211.0 * 211.0 / 9.80665).epsilon(0.01));
}

TEST_CASE("на радиусе поражения стоящего в поле ранит в половине случаев, лежащего реже") {
    const MapDesc field = make_flat_map(100, 100);
    const double standing = wounded_share(field, {50, 50, 0}, Stance::Standing, {50, 20, 0}, 1500);
    CHECK(standing == doctest::Approx(0.5).epsilon(0.1));
    CHECK(wounded_share(field, {50, 50, 0}, Stance::Prone, {50, 20, 0}) < 0.5 * standing);
    CHECK(wounded_share(field, {50, 25, 0}, Stance::Standing, {50, 20, 0}) > 0.99);
}

TEST_CASE("окоп и перекрытие защищают от осколков") {
    const Vec3 inside{49.5f, 50, -1.1f};
    CHECK(wounded_share(trench_map(), inside, Stance::Standing, {44, 50, 0}) == 0.0);
    CHECK(wounded_share(trench_map(), inside, Stance::Prone, {55, 50, 0}) == 0.0);
    CHECK(wounded_share(trench_map(), inside, Stance::Standing, {49.5f, 53, -1.1f}) > 0.9);  // мина в самом окопе

    MapDesc roofed = trench_map();
    roofed.obstacles.push_back({{48.5f, 40, 0.55f}, {50.5f, 60, 0.9f}, Material::Wood});
    CHECK(wounded_share(roofed, inside, Stance::Standing, {49.5f, 50, 0.9f}) == 0.0);  // на крышу
}

TEST_CASE("взрыв под низким потолком остаётся под ним и ранит того, кого видно понизу") {
    MapDesc map = make_flat_map(100, 100);
    map.obstacles.push_back({{48, 48, 0.1f}, {52, 52, 0.5f}, Material::Concrete});
    Range field(map);
    field.add({53.5f, 50, 0}, Stance::Prone);
    for (int i = 0; i < 20; ++i) field.fire({std::nullopt, weapon("Ф-1"), {51.5f, 50, 0.05f}, {51.5f, 50, 0.05f}});
    CHECK_FALSE(field.all<Hit>().empty());
}

TEST_CASE("взрыв прямо над головой ранит сверху") {
    Range field;
    field.add({50, 50, 0});
    field.fire({std::nullopt, weapon("82-мм миномёт"), {50, 50, 10}, {50, 50, 0}});
    REQUIRE_FALSE(field.all<Hit>().empty());
    for (const auto& [tick, hit] : field.all<Hit>()) {
        CHECK(hit.wound.region == BodyRegion::Head);
        CHECK(hit.travel_direction.z < 0.0f);
    }
}

TEST_CASE("граната рвётся по запалу рядом с целью и ранит без разбора") {
    for (const char* name : {"РГД-5", "Ф-1"}) {
        CAPTURE(name);
        Range field;
        const FighterId thrower = field.add({50, 20, 0}, Stance::Standing, true, 1.5707963f);
        for (int i = 0; i < 100; ++i) {
            const Tick thrown = field.clock.tick;
            field.events.clear();
            field.fire({thrower, weapon(name), {50, 20, 1.68f}, {50, 40, 0}});
            const auto bursts = field.all<Explosion>();
            REQUIRE(bursts.size() == 1);
            const double after = static_cast<double>(bursts[0].first - thrown) / 20.0;
            CHECK(after >= 3.2);
            CHECK(after <= 4.25);  // запал до 4,2 с, событие приходит в конце шага
            CHECK(length(bursts[0].second.position - Vec3{50, 40, 0}) < 0.5f);
            CHECK(field.all<ShotFired>().empty());
            for (const Stamped& each : field.events) CHECK(each.event.cause == thrower);
        }
    }
    Range field;
    const FighterId thrower = field.add({50, 20, 0});
    field.fire({thrower, weapon("Ф-1"), {50, 20, 1.4f}, {50, 21, 0}});
    REQUIRE_FALSE(field.all<Hit>().empty());
    CHECK(field.all<Hit>()[0].second.target == thrower);
}

TEST_CASE("дальше своей силы гранату не бросить, в стену она упирается") {
    Range field;
    field.fire({std::nullopt, weapon("РГД-5"), {50, 5, 0.1f}, {50, 95, 0}});
    CHECK(field.all<Explosion>()[0].second.position.y == doctest::Approx(50).epsilon(0.02));  // 45 м

    MapDesc walled = make_flat_map(100, 100);
    walled.obstacles.push_back({{40, 20, 0}, {60, 21, 10}, Material::Brick});
    Range yard(walled);
    yard.fire({std::nullopt, weapon("РГД-5"), {50, 10, 1.5f}, {50, 30, 0}});
    const Vec3 burst = yard.all<Explosion>()[0].second.position;
    CHECK(burst.y == doctest::Approx(20).epsilon(0.001));
    CHECK(burst.z < 0.01f);
}

TEST_CASE("дальше предела разлёта осколки не ранят") {
    Range field;
    field.add({50, 50, 0});
    for (int i = 0; i < 300; ++i) field.fire({std::nullopt, weapon("РГД-5"), {50, 5, 1.0f}, {50, 24, 0}});  // 26 м
    CHECK(field.all<Hit>().empty());
}

TEST_CASE("лежащего головой к взрыву ранит чаще в голову, ногами к взрыву чаще в ноги") {
    const auto regions = [](float facing) {
        Range field;
        field.add({50, 50, 0}, Stance::Prone, false, facing);
        for (int i = 0; i < 300; ++i) field.fire({std::nullopt, weapon("82-мм миномёт"), kMortar, {40, 50, 0}});
        std::map<BodyRegion, int> count;
        for (const auto& [tick, hit] : field.all<Hit>()) ++count[hit.wound.region];
        return count;
    };
    auto head_first = regions(kToWest), feet_first = regions(kToEast);
    CHECK(head_first[BodyRegion::Head] > 5 * head_first[BodyRegion::Leg]);
    CHECK(feet_first[BodyRegion::Leg] > 5 * feet_first[BodyRegion::Head]);
}

TEST_CASE("раны от осколков: доли мест и тяжести похожи на правду") {
    Range field;
    for (int i = 0; i < 12; ++i) {
        const float angle = static_cast<float>(i) * 0.5236f;
        field.add({50 + 15 * std::cos(angle), 50 + 15 * std::sin(angle), 0}, Stance::Standing, false, angle * 3.0f);
    }
    for (int i = 0; i < 300; ++i) field.fire({std::nullopt, weapon("82-мм миномёт"), kMortar, {50, 50, 0}});
    std::map<BodyRegion, double> regions;
    double heavy = 0.0;
    const auto hits = field.all<Hit>();
    REQUIRE(hits.size() > 2000);
    for (const auto& [tick, hit] : hits) {
        regions[hit.wound.region] += 1.0 / static_cast<double>(hits.size());
        heavy += hit.wound.severity > 0.66f ? 1.0 / static_cast<double>(hits.size()) : 0.0;
        CHECK(hit.wound.severity >= 0.0f);
        CHECK(hit.wound.severity <= 1.0f);
        CHECK(hit.wound.bleeding <= hit.wound.severity);
    }
    // Госпитали 2014-2017: голова 16,8%, руки 21,4%, ноги 30,6%. Там раненые, а здесь все попадания, поэтому допуск широкий.
    CHECK(regions[BodyRegion::Head] == doctest::Approx(0.168).epsilon(0.3));
    CHECK(regions[BodyRegion::Arm] == doctest::Approx(0.214).epsilon(0.3));
    CHECK(regions[BodyRegion::Leg] == doctest::Approx(0.306).epsilon(0.4));
    CHECK(heavy > 0.10);  // в поле тяжёлых больше, чем в госпитале
    CHECK(heavy < 0.30);
}
