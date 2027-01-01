// Карта прототипа: все места с рисунка местности стоят где надо, и видимость та, на которой держится сцена боя.

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <initializer_list>
#include <memory>
#include <string>

#include "callsign/contracts/body_shape.hpp"
#include "callsign/data/loader.hpp"
#include "callsign/terrain/terrain.hpp"
#include "doctest/doctest.h"

using namespace callsign;

namespace {

const BodyShapes& body() {
    static const BodyShapes shapes = make_data()->load_catalog(CALLSIGN_DATA_DIR).body;
    return shapes;
}

const MapDesc& prototype_map() {
    static const MapDesc map = make_data()->load_map(std::filesystem::path(CALLSIGN_DATA_DIR) / "maps/prototype.toml");
    return map;
}

const Terrain& land() {
    static const std::unique_ptr<Terrain> terrain = make_terrain(prototype_map());
    return *terrain;
}

Pose at(Vec2 place, Stance stance, bool exposed) {
    Pose pose;
    pose.position = {place.x, place.y, land().height_at(place)};
    pose.stance = stance;
    pose.exposed = exposed;
    return pose;
}

Pose aiming(Vec2 place) { return at(place, Stance::Standing, true); }
Pose walking(Vec2 place) { return at(place, Stance::Standing, false); }
Pose crouching(Vec2 place) { return at(place, Stance::Crouching, false); }
Pose lying(Vec2 place) { return at(place, Stance::Prone, false); }
Pose lying_aiming(Vec2 place) { return at(place, Stance::Prone, true); }

// Доходит ли луч хоть до одной из девяти точек тела: три высоты, середина и оба бока.
bool reaches(Vec3 from, const Pose& target, RayKind ray) {
    const BodyShape shape = body().at(target);
    const Vec3 way = target.position - from;
    const float distance = std::hypot(way.x, way.y);
    const Vec3 side{-way.y / distance * shape.half_width_m, way.x / distance * shape.half_width_m, 0.0f};
    for (const float height : {0.95f, 0.5f, 0.1f}) {
        for (const float shift : {0.0f, -0.95f, 0.95f}) {
            const Vec3 point = target.position + side * shift + Vec3{0.0f, 0.0f, shape.top_m * height};
            if (land().visibility({from, point, ray}).visible) return true;
        }
    }
    return false;
}

bool sees(const Pose& who, const Pose& whom) { return reaches(eye_position(body(), who), whom, RayKind::Sight); }
bool can_hit(const Pose& who, const Pose& whom) { return reaches(muzzle_position(body(), who), whom, RayKind::Bullet); }

Vec2 between(Vec2 a, Vec2 b, float share) { return {a.x + (b.x - a.x) * share, a.y + (b.y - a.y) * share}; }

void check_floor(std::initializer_list<Vec2> line, float height) {
    for (const Vec2* a = line.begin(); a + 1 != line.end(); ++a) {
        for (int i = 0; i <= 40; ++i) {
            const Vec2 p = between(a[0], a[1], static_cast<float>(i) / 40.0f);
            INFO(p.x, " ", p.y);
            CHECK(land().height_at(p) == doctest::Approx(height));
        }
    }
}

// Места из сцены боя.
constexpr Vec2 listening_post{25, 45};
constexpr Vec2 left_cell{66, 34};
constexpr Vec2 right_cell{77, 32.2f};
constexpr Vec2 shallow_trench{48, 33.75f};
constexpr Vec2 enemy_gun{14, 88};
constexpr Vec2 ravine_exit{54.5f, 74};
constexpr Vec2 defenders[] = {{19.5f, 34.25f}, {26, 31}, {39, 32.25f}, {60, 32}, left_cell, {68, 33.25f}, right_cell, {81, 33.75f}};

}  // namespace

TEST_CASE("карта 100 на 100 метров, вокруг ровное поле") {
    CHECK(prototype_map().width_m() == 100.0f);
    CHECK(prototype_map().depth_m() == 100.0f);
    for (const Vec2 p : {Vec2{25, 10}, Vec2{50, 15}, Vec2{30, 90}, Vec2{80, 80}, Vec2{95, 5}}) CHECK(land().height_at(p) == 0.0f);
}

TEST_CASE("окопы и ходы нужной глубины по всей длине") {
    check_floor({{18, 35}, {26, 31}, {35, 35}, {41, 31}}, -1.1f);   // вторая позиция
    check_floor({{57, 31}, {66, 34}, {74, 31}, {84, 35}}, -1.1f);   // первая позиция
    check_floor({{42, 31.375f}, {49, 34}, {56, 31.375f}}, -0.6f);   // недорытый ход
    check_floor({{24, 33.25f}, {22.5f, 38}, {25, 45}}, -0.6f);      // ход к посту слухача
    check_floor({{69, 30.375f}, {66, 24}, {71, 15}, {64, 7}, {67, 0}}, -1.5f);  // ход в тыл
}

TEST_CASE("брустверы со стороны противника") {
    for (const Vec2 p : {Vec2{22, 34.5f}, Vec2{30, 34.25f}, Vec2{61.5f, 33.75f}, Vec2{79, 34.5f}}) {
        INFO(p.x, " ", p.y);
        CHECK(land().height_at({p.x, p.y - 2.75f}) <= 0.0f);
        float top = -10.0f;
        for (float y = p.y - 1.0f; y <= p.y + 1.0f; y += 0.25f) top = std::max(top, land().height_at({p.x, y}));
        CHECK(top == doctest::Approx(0.55f));
    }
}

TEST_CASE("остальные места с рисунка") {
    CHECK(land().height_at({1.25f, 50}) == doctest::Approx(-0.1f));  // колея дороги
    CHECK(land().height_at({58, 90}) == doctest::Approx(-2.5f));     // лощина
    CHECK(land().height_at(ravine_exit) == doctest::Approx(-2.5f));
    CHECK(land().height_at({54.5f, 67.5f}) == 0.0f);                 // здесь лощина уже кончилась
    CHECK(land().height_at({44, 61.4f}) == doctest::Approx(1.5f));   // куча
    CHECK(land().height_at({90, 20}) == doctest::Approx(-1.2f));     // окоп для техники
    for (const Vec2 p : {Vec2{28, 68}, Vec2{33, 58}, Vec2{44, 47}, Vec2{47, 40}, Vec2{54, 25}, Vec2{38, 22}, Vec2{64, 43},
                         Vec2{70, 52}, Vec2{78, 62}, Vec2{88, 40}}) {
        INFO("воронка ", p.x, " ", p.y);
        CHECK(land().height_at(p) == doctest::Approx(-0.5f));
    }
}

TEST_CASE("от мин сверху укрывают щели и блиндаж, окопы нет") {
    for (const Vec2 p : {Vec2{31, 25}, Vec2{31, 26}, Vec2{79, 25}, Vec2{79, 26}, Vec2{74, 14}, Vec2{71.9f, 14.7f}}) {
        const Vec3 floor{p.x, p.y, land().height_at(p)};
        INFO(p.x, " ", p.y);
        CHECK(floor.z + body().at(Stance::Standing, false).top_m <= 0.0f);  // стоящий не упирается в перекрытие
        CHECK(land().has_overhead_cover(floor));
    }
    for (const Vec2 p : defenders) CHECK_FALSE(land().has_overhead_cover({p.x, p.y, land().height_at(p)}));
    CHECK_FALSE(land().has_overhead_cover({71, 15, -1.5f}));  // ход в тыл мимо блиндажа открыт
}

TEST_CASE("в окопе боец скрыт, а поднявшись, видит поле") {
    for (const Vec2 p : defenders) {
        INFO(p.x, " ", p.y);
        const Pose enemy = walking({50, 62});
        CHECK_FALSE(sees(enemy, walking(p)));
        CHECK(sees(enemy, aiming(p)));
        CHECK(sees(aiming(p), enemy));
        CHECK(can_hit(aiming(p), enemy));
    }
}

TEST_CASE("недорытый ход: идущего в рост видно и достать, лежащего нет") {
    const Pose gun = lying_aiming(enemy_gun);
    CHECK(sees(gun, walking(shallow_trench)));
    CHECK(can_hit(gun, walking(shallow_trench)));
    CHECK_FALSE(can_hit(gun, lying(shallow_trench)));
    CHECK_FALSE(sees(gun, lying(shallow_trench)));
}

TEST_CASE("пулемёт из посадки достаёт левую ячейку, а правую закрывает куча") {
    for (const Pose& gun : {lying_aiming(enemy_gun), at(enemy_gun, Stance::Crouching, true), aiming(enemy_gun)}) {
        CHECK(sees(gun, aiming(left_cell)));
        CHECK(can_hit(gun, aiming(left_cell)));
        CHECK_FALSE(sees(gun, aiming(right_cell)));
        CHECK_FALSE(can_hit(gun, aiming(right_cell)));
        CHECK_FALSE(can_hit(aiming(right_cell), gun));
    }
}

TEST_CASE("с левого края второй позиции пулемётчика не видно, правее видно") {
    const Pose gunner = at(enemy_gun, Stance::Crouching, true);
    for (const Vec2 p : {Vec2{18, 35}, defenders[0], defenders[1], Vec2{33.5f, 34.35f}}) {
        INFO(p.x, " ", p.y);
        CHECK_FALSE(sees(aiming(p), gunner));
    }
    // Вслепую сквозь листву долетает часть пуль. От самого края, (18, 35), все линии закрыты стволами.
    for (const Vec2 p : {defenders[0], defenders[1]}) CHECK(can_hit(aiming(p), gunner));
    for (const Vec2 p : {Vec2{35, 35}, defenders[2], defenders[3], left_cell}) {
        INFO(p.x, " ", p.y);
        CHECK(sees(aiming(p), gunner));
    }
}

TEST_CASE("с поста слухача посадка чёрная") {
    for (const Vec2 p : {enemy_gun, Vec2{15.5f, 91}, Vec2{12, 90}, Vec2{10, 93}}) {
        INFO(p.x, " ", p.y);
        CHECK_FALSE(sees(at(listening_post, Stance::Crouching, true), walking(p)));
        CHECK_FALSE(sees(aiming(listening_post), walking(p)));
    }
}

TEST_CASE("посадка скрывает идущего по ней от всех окопов") {
    // Дальше 88 м начинается просвет у пулемёта, там идущего видно.
    for (float y = 40.0f; y <= 88.0f; y += 1.0f) {
        for (const Vec2 p : defenders) {
            INFO(p.x, " ", p.y, " -> ", y);
            CHECK_FALSE(sees(aiming(p), walking({11, y})));
        }
    }
}

TEST_CASE("лощина скрывает подход, а на выходе тройка видна из правой ячейки до самого хода") {
    for (const Vec2 p : defenders) {
        for (const Vec2 enemy : {Vec2{62.5f, 99}, Vec2{58, 90}, Vec2{59, 85}, Vec2{60, 80}, ravine_exit}) {
            INFO(p.x, " -> ", enemy.x, " ", enemy.y);
            CHECK_FALSE(sees(aiming(p), walking(enemy)));
        }
    }
    for (int i = 0; i <= 33; ++i) {
        const Vec2 enemy = between({54, 70}, {49.5f, 37}, static_cast<float>(i) / 33.0f);
        INFO(enemy.x, " ", enemy.y);
        CHECK(sees(aiming(right_cell), walking(enemy)));
        CHECK(can_hit(aiming(right_cell), walking(enemy)));
    }
}

TEST_CASE("залёгшие на скате лощины могут стрелять по окопу") {
    CHECK(can_hit(lying_aiming({54, 68.4f}), aiming(left_cell)));
    CHECK(sees(lying_aiming({54, 68.4f}), aiming(left_cell)));
}

TEST_CASE("высокая трава закрывает обзор сбоку, но не стоящему") {
    const Pose in_field = crouching({82, 70});
    CHECK_FALSE(sees(crouching({99.5f, 98}), crouching({99.5f, 48})));
    CHECK_FALSE(sees(in_field, crouching({95, 70})));
    CHECK(sees(aiming({99.5f, 98}), aiming({99.5f, 48})));
}
