#include <limits>
#include <queue>

#include "callsign/contracts/random.hpp"
#include "field.hpp"

using namespace field;

namespace {

// Заведомо простой поиск: кратчайшее число метров по клеткам, без цены подъёма. Бесконечность: не дойти.
float simple_distance(const Field& f, Vec2 from, Vec2 to) {
    const int side = static_cast<int>(f.map.width_m() / f.map.cell_m);
    const float width = body().at(Stance::Standing, false).half_width_m - 0.00005f;  // почти вплотную, как и сама часть: щель на миллиметр уже тела это не проход
    const auto center = [&](int i) { return Vec2{(static_cast<float>(i % side) + 0.5f) * 0.25f, (static_cast<float>(i / side) + 0.5f) * 0.25f}; };
    const auto cell = [&](Vec2 p) { return static_cast<int>(p.y / 0.25f) * side + static_cast<int>(p.x / 0.25f); };
    std::vector<float> best(static_cast<std::size_t>(side * side), std::numeric_limits<float>::infinity());
    std::priority_queue<std::pair<float, int>, std::vector<std::pair<float, int>>, std::greater<>> open;
    open.push({0.0f, cell(from)});
    best[static_cast<std::size_t>(cell(from))] = 0.0f;
    while (!open.empty()) {
        const auto [cost, i] = open.top();
        open.pop();
        if (i == cell(to)) return cost;
        if (cost > best[static_cast<std::size_t>(i)]) continue;
        for (const auto& [dx, dy] : {std::pair{1, 0}, {-1, 0}, {0, 1}, {0, -1}}) {
            const int x = i % side + dx, y = i / side + dy;
            if (x < 0 || y < 0 || x >= side || y >= side) continue;
            const int next = y * side + x;
            const float rise = std::abs(f.terrain->height_at(center(next)) - f.terrain->height_at(center(i)));
            if (f.touches(center(next), width) || rise > number("max_wall_m")) continue;
            if (cost + 0.25f >= best[static_cast<std::size_t>(next)]) continue;
            best[static_cast<std::size_t>(next)] = cost + 0.25f;
            open.push({cost + 0.25f, next});
        }
    }
    return std::numeric_limits<float>::infinity();
}

}  // namespace

TEST_CASE("по ровному полю путь это прямая до самой цели") {
    Field f = flat();
    f.build();
    const auto path = f.navigation->find_path({{3.1f, 4.2f, 0}, {71.3f, 55.7f, 0}});
    REQUIRE(path);
    CHECK(*path == std::vector<Vec3>{{71.3f, 55.7f, 0}});
    CHECK(f.navigation->find_path({{5, 5, 0}, {5, 5, 0}}) == std::vector<Vec3>{{5, 5, 0}});
}

TEST_CASE("стену обходит, сквозь листву идёт прямо") {
    Field f = flat();
    SUBCASE("стена") {
        f.put({50, 20, 0}, {50.2f, 60, 2});
        f.build();
        const Vec3 from = f.at(45, 50), to = f.at(55, 50);
        const auto path = f.navigation->find_path({from, to});
        REQUIRE(path);
        const auto length = f.walk(from, *path);
        REQUIRE(length);
        CHECK(*length == doctest::Approx(2 * std::hypot(5.0f, 10.25f)).epsilon(0.05));  // через ближний конец, y = 60
        CHECK(path->size() <= 6);
        CHECK(ground(path->back()) == Vec2{55, 50});
    }
    SUBCASE("листва") {
        f.put({50, 20, 0}, {52, 60, 2}, Material::Foliage);
        f.build();
        CHECK(f.navigation->find_path({f.at(45, 50), f.at(55, 50)})->size() == 1);
    }
}

TEST_CASE("куда пройти нельзя, туда пути нет") {
    Field f = flat();
    // Комната без двери, а рядом комната с дверью 70 см и комната со щелью 40 см.
    for (const float x : {20.0f, 40.0f, 60.0f}) {
        f.put({x, 20, 0}, {x + 6, 20.2f, 3});
        f.put({x, 26, 0}, {x + 6, 26.2f, 3});
        f.put({x, 20, 0}, {x + 0.2f, 26.2f, 3});
    }
    f.put({25.8f, 20, 0}, {26, 26.2f, 3});
    f.put({45.8f, 20, 0}, {46, 22.9f, 3});
    f.put({45.8f, 23.6f, 0}, {46, 26.2f, 3});
    f.put({65.8f, 20, 0}, {66, 22.9f, 3});
    f.put({65.8f, 23.3f, 0}, {66, 26.2f, 3});
    f.build();
    const Vec3 outside = f.at(80, 50);
    CHECK_FALSE(f.navigation->find_path({outside, f.at(23, 23)}));
    CHECK_FALSE(f.navigation->find_path({f.at(23, 23), outside}));
    CHECK(f.navigation->find_path({outside, f.at(43, 23)}));
    CHECK_FALSE(f.navigation->find_path({outside, f.at(63, 23)}));

    CHECK_FALSE(f.navigation->find_path({outside, f.at(20.1f, 23)}));  // внутри стены
    CHECK_FALSE(f.navigation->find_path({outside, {120, 50, 0}}));
    CHECK_FALSE(f.navigation->find_path({{-1, 50, 0}, outside}));
    CHECK_FALSE(f.navigation->find_path({outside, {std::numeric_limits<float>::quiet_NaN(), 50, 0}}));
}

TEST_CASE("прижатый к стене боец может отойти, но не сквозь неё") {
    Field f = flat();
    f.put({50, 20, 0}, {50.2f, 60, 2});
    f.build();
    const Vec3 from = f.at(49.95f, 40);
    const auto away = f.navigation->find_path({from, f.at(40, 40)});
    REQUIRE(away);
    CHECK(away->size() == 1);
    const auto around = f.navigation->find_path({from, f.at(60, 40)});
    REQUIRE(around);
    for (const Vec3& p : *around) CHECK_FALSE(f.touches(ground(p), 0.24f));
    CHECK(std::any_of(around->begin(), around->end(), [](Vec3 p) { return p.y < 20 || p.y > 60; }));
}

TEST_CASE("начал на миллиметр ближе полуширины: вдоль стены идёт, но ближе к ней не подходит") {
    Field f = flat();
    f.put({50, 20, 0}, {50.2f, 60, 2});
    f.build();
    const Vec3 from = f.at(49.751f, 40);
    REQUIRE(f.touches(ground(from), 0.25f));
    for (const Vec2 to : {Vec2{49.74f, 55}, {49.7f, 30}, {50.1f, 65}, {51, 40}, {40, 40}}) {
        CAPTURE(to.x); CAPTURE(to.y);
        const auto path = f.navigation->find_path({from, f.at(to.x, to.y)});
        REQUIRE(path);
        CHECK(f.walk(from, *path));
    }
}

TEST_CASE("окоп рядом обходит, длинный пересекает, высокую стенку не берёт") {
    Field f = flat();
    SUBCASE("короткий окоп обойти дешевле") {
        f.dig({48, 50}, {52, 51}, -1.1f);
        f.build();
        const auto path = f.navigation->find_path({f.at(50, 45), f.at(50, 56)});
        REQUIRE(path);
        CHECK(path->size() > 1);
        for (const Vec3& p : *path) CHECK(p.z == 0.0f);
    }
    SUBCASE("окоп через всю карту переходит") {
        f.dig({0, 50}, {100, 51}, -1.1f);
        f.build();
        CHECK(f.navigation->find_path({f.at(50, 45), f.at(50, 56)})->size() == 1);
    }
    SUBCASE("обрыв выше предела это стена в обе стороны") {
        f.dig({0, 50}, {100, 100}, -(number("max_wall_m") + 0.1f));
        f.build();
        CHECK_FALSE(f.navigation->find_path({f.at(50, 45), f.at(50, 56)}));
        CHECK_FALSE(f.navigation->find_path({f.at(50, 56), f.at(50, 45)}));
    }
}

TEST_CASE("под перекрытием проходит, если помещается в рост") {
    for (const bool fits : {true, false}) {
        CAPTURE(fits);
        Field f = flat();
        f.dig({0, 50}, {100, 100}, -3.0f);  // спуститься можно только по ходу
        for (int i = 0; i < 12; ++i) f.dig({49, 50 + 0.25f * static_cast<float>(i)}, {51, 56}, -0.25f * static_cast<float>(i + 1));
        const float roof = fits ? -1.3f : -1.4f;
        f.put({48, 55, roof}, {52, 58, 0});
        f.put({40, 49, -3}, {49, 58, 3});
        f.put({51, 49, -3}, {60, 58, 3});
        f.build();
        const Vec3 from = f.at(50, 45), to = f.at(50, 70);
        const auto path = f.navigation->find_path({from, to});
        CHECK(path.has_value() == fits);
        if (path) CHECK(f.walk(from, *path));
    }
}

TEST_CASE("угол высокой стенки не срезает и через узкий уступ её не берёт") {
    // Четыре клетки у точки (12.5, 12.5): внизу слева ровно, вверху справа высоко, сбоку ступень вполовину ниже.
    for (const float side : {0.0f, 1.3f, 2.6f}) {
        CAPTURE(side);
        Field f(make_flat_map(25.0f, 25.0f));
        f.dig({12.5f, 0}, {25, 12.5f}, side);
        f.dig({0, 12.5f}, {12.5f, 25}, side);
        f.dig({12.5f, 12.5f}, {25, 25}, 2.6f);
        f.build();
        for (const float shift : {-0.02f, -0.001f, 0.0f, 0.001f, 0.02f}) {
            CAPTURE(shift);
            const Vec3 from = f.at(11.5f + shift, 11.5f), to = f.at(13.5f + shift, 13.5f);
            const auto path = f.navigation->find_path({from, to});
            CHECK(path.has_value() == (side == 1.3f));  // по ступени в обход угла можно
            if (!path) continue;
            CHECK(path->size() > 1);
            CHECK(f.walk(from, *path));
        }
    }
}

TEST_CASE("случайные поля: путь цел и находится всегда, когда его находит простой поиск") {
    int found = 0, missing = 0;
    for (std::uint64_t seed = 1; seed <= 40; ++seed) {
        CAPTURE(seed);
        Random random(seed, 1);
        Field f(make_flat_map(25.0f, 25.0f));
        for (int i = 0; i < 6; ++i) {
            const Vec2 low{random.between(0, 22), random.between(0, 22)};
            const Vec2 size{random.between(1, 8), random.between(1, 8)};
            const float height = random.between(-3.5f, 3.0f);
            f.dig(low, {low.x + size.x, low.y + size.y}, height);
        }
        for (int i = 0; i < 25; ++i) {
            const float x = random.between(0, 22), y = random.between(0, 22);
            const bool along = random.chance(0.5f);
            const float span = random.between(1, 7);
            f.put({x, y, -3}, {x + (along ? span : 0.1f), y + (along ? 0.1f : span), 3});
        }
        f.build();
        for (int i = 0; i < 12; ++i) {
            const auto cell_center = [&] { return (std::floor(random.between(0, 100)) + 0.5f) * 0.25f; };
            const Vec2 a{cell_center(), cell_center()}, b{cell_center(), cell_center()};
            if (f.touches(a, 0.249f) || f.touches(b, 0.249f)) continue;
            CAPTURE(a.x); CAPTURE(a.y); CAPTURE(b.x); CAPTURE(b.y);
            const Vec3 from = f.at(a.x, a.y), to = f.at(b.x, b.y);
            const auto path = f.navigation->find_path({from, to});
            const float simple = simple_distance(f, a, b);
            if (std::isfinite(simple)) CHECK(path.has_value());
            if (!path) {
                ++missing;
                continue;
            }
            ++found;
            const auto length = f.walk(from, *path);
            REQUIRE(length);
            // Из-за подъёмов может выбрать путь длиннее, но цена каждого подъёма ограничена.
            CHECK(*length >= std::hypot(a.x - b.x, a.y - b.y) - 0.01f);
        }
    }
    CHECK(found > 30);
    CHECK(missing > 5);
}

TEST_CASE("без подъёмов путь не длиннее кратчайшего по клеткам") {
    Random random(7, 1);
    Field f(make_flat_map(25.0f, 25.0f));
    for (int i = 0; i < 30; ++i) {
        const float x = random.between(0, 22), y = random.between(0, 22);
        const bool along = random.chance(0.5f);
        f.put({x, y, 0}, {x + (along ? 3.0f : 0.1f), y + (along ? 0.1f : 3.0f), 3});
    }
    f.build();
    int found = 0;
    for (int i = 0; i < 60; ++i) {
        const Vec2 a{(std::floor(random.between(0, 100)) + 0.5f) * 0.25f, 0.625f}, b{(std::floor(random.between(0, 100)) + 0.5f) * 0.25f, 24.375f};
        if (f.touches(a, 0.249f) || f.touches(b, 0.249f)) continue;
        const auto path = f.navigation->find_path({f.at(a.x, a.y), f.at(b.x, b.y)});
        const float simple = simple_distance(f, a, b);
        if (!std::isfinite(simple)) continue;
        REQUIRE(path);
        ++found;
        CHECK(*f.walk(f.at(a.x, a.y), *path) <= simple + 0.01f);
    }
    CHECK(found > 20);
}

TEST_CASE("карта прототипа: пути между случайными местами целы") {
    const Field& f = prototype();
    Random random(3, 1);
    int found = 0;
    for (int i = 0; i < 60; ++i) {
        const Vec3 from = random_place(f, random, 0, 100), to = random_place(f, random, 0, 100);
        if (f.touches(ground(from), 0.25f) || f.touches(ground(to), 0.25f)) continue;
        CAPTURE(from.x); CAPTURE(from.y); CAPTURE(to.x); CAPTURE(to.y);
        const auto path = f.navigation->find_path({from, to});
        REQUIRE(path);
        CHECK(f.walk(from, *path));
        ++found;
    }
    CHECK(found > 40);
}

TEST_CASE("карта прототипа: из окопа в окоп идёт ходами, а в щель под перекрытие заходит") {
    const Field& f = prototype();
    const Vec3 from = f.at(66, 34);
    const auto path = f.navigation->find_path({from, f.at(81, 33.75f)});
    REQUIRE(path);
    for (const Vec3& p : *path) CHECK(p.z == doctest::Approx(-1.1f));
    for (const Vec2 shelter : {Vec2{31, 25}, Vec2{79, 25}, Vec2{74, 14}}) {
        CAPTURE(shelter.x);
        const auto way = f.navigation->find_path({from, f.at(shelter.x, shelter.y)});
        REQUIRE(way);
        CHECK(f.walk(from, *way));
    }
}
