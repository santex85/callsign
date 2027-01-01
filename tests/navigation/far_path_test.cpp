// Дальний путь кусками: find_path_start.
#include "field.hpp"

using namespace field;

namespace {

// Две на две карты прототипа: есть и окопы, и деревья, и куда идти далеко.
const Field& big() {
    static const Field field = [] {
        const MapDesc block = make_data()->load_map(std::filesystem::path(CALLSIGN_DATA_DIR) / "maps/prototype.toml");
        MapDesc map = block;
        map.tiles.clear();
        map.obstacles.clear();
        map.tiles_x *= 2;
        map.tiles_y *= 2;
        for (int y = 0; y < map.tiles_y; ++y) {
            for (int x = 0; x < map.tiles_x; ++x) {
                MapTile tile = block.tiles[static_cast<std::size_t>(y % block.tiles_y * block.tiles_x + x % block.tiles_x)];
                tile.x = x;
                tile.y = y;
                map.tiles.push_back(std::move(tile));
            }
        }
        for (const Vec3 shift : {Vec3{}, Vec3{block.width_m(), 0, 0}, Vec3{0, block.depth_m(), 0}, Vec3{block.width_m(), block.depth_m(), 0}}) {
            for (Obstacle o : block.obstacles) {
                o.min = o.min + shift;
                o.max = o.max + shift;
                map.obstacles.push_back(o);
            }
        }
        Field f(std::move(map));
        f.build();
        return f;
    }();
    return field;
}

float flat(Vec3 a, Vec3 b) { return std::hypot(a.x - b.x, a.y - b.y); }

float length_of(Vec3 from, const std::vector<Vec3>& path) {
    float total = 0.0f;
    for (const Vec3& p : path) total += flat(from, p), from = p;
    return total;
}

// Идёт как боец: новый кусок просит за 10 м до конца старого. Длина всей дороги или nullopt, если не дошёл.
std::optional<float> go(const Field& f, Vec3 from, Vec3 to) {
    float walked = 0.0f;
    for (int pieces = 0; pieces < 50; ++pieces) {
        const auto path = f.navigation->find_path_start({from, to});
        if (!path || path->empty() || !f.walk(from, *path)) return std::nullopt;
        const float left = flat(path->back(), to);
        if (left == 0.0f) return walked + length_of(from, *path);
        if (left < 5.0f) return std::nullopt;  // обещано: промежуточная точка не ближе
        float go_m = length_of(from, *path) - 10.0f;
        if (go_m <= 0.0f) return std::nullopt;
        for (const Vec3& p : *path) {
            const float leg = flat(from, p);
            const float share = leg > go_m ? go_m / leg : 1.0f;
            from = f.at(from.x + (p.x - from.x) * share, from.y + (p.y - from.y) * share);
            walked += leg * share;
            go_m -= leg;
            if (go_m <= 0.0f) break;
        }
    }
    return std::nullopt;
}

}  // namespace

TEST_CASE("дальний путь кусками доводит туда же, куда целый, и почти той же длины") {
    const Field& f = big();
    Random random(4, 1);
    double whole = 0.0, pieces = 0.0;
    int found = 0, missing = 0;
    for (int i = 0; i < 60; ++i) {
        const Vec3 from = random_place(f, random, 1, 199), to = random_place(f, random, 1, 199);
        if (f.touches(ground(from), 0.25f) || f.touches(ground(to), 0.25f)) continue;  // внутри дерева не стоят
        CAPTURE(i);
        const auto path = f.navigation->find_path({from, to});
        const auto walked = go(f, from, to);
        REQUIRE(path.has_value() == walked.has_value());
        if (!path) {
            CHECK_FALSE(f.navigation->find_path_start({from, to}));
            ++missing;
            continue;
        }
        whole += length_of(from, *path);
        pieces += *walked;
        CHECK(*walked < 1.25f * length_of(from, *path) + 2.0f);
        ++found;
    }
    CHECK(found > 40);
    CHECK(pieces < 1.03 * whole);
}

TEST_CASE("до близкой цели кусок это весь путь") {
    const Field& f = big();
    Random random(7, 1);
    int compared = 0;
    for (int i = 0; i < 100; ++i) {
        const Vec3 from = random_place(f, random, 30, 170);
        const float x = from.x + random.between(-8, 8);
        const float y = from.y + random.between(-8, 8);
        const PathQuery query{from, f.at(x, y)};
        const auto path = f.navigation->find_path(query);
        if (path && length_of(query.from, *path) > 20.0f) continue;
        CHECK(f.navigation->find_path_start(query) == path);
        ++compared;
    }
    CHECK(compared > 80);
}

TEST_CASE("дальний путь обходит длинную стену, а в закрытую комнату его нет") {
    Field f(make_flat_map(200, 200));
    f.put({0, 100, 0}, {180, 100.5f, 3});  // проход только справа
    f.put({20, 150, 0}, {26, 150.2f, 3});  // комната без двери
    f.put({20, 156, 0}, {26, 156.2f, 3});
    f.put({20, 150, 0}, {20.2f, 156.2f, 3});
    f.put({25.8f, 150, 0}, {26, 156.2f, 3});
    f.build();
    const Vec3 from = f.at(20, 95), to = f.at(20, 105);
    const auto path = f.navigation->find_path({from, to});
    REQUIRE(path);
    const auto walked = go(f, from, to);
    REQUIRE(walked);
    CHECK(*walked < 1.05f * length_of(from, *path));
    CHECK_FALSE(f.navigation->find_path_start({from, f.at(23, 153)}));
}

TEST_CASE("дальний путь не срезает угол высокой стенки") {
    Field f(make_flat_map(100, 100));
    f.dig({30, 50}, {100, 51}, 2.6f);  // вал, который не взять: идти вокруг его левого угла
    f.build();
    for (float x = 31.0f; x < 90.0f; x += 7.0f) {
        CAPTURE(x);
        CHECK(go(f, f.at(x, 40), f.at(x + 5.0f, 60)));
    }
}

TEST_CASE("промежуточная точка не оказывается рядом с целью") {
    for (float end = 20.0f; end < 50.0f; end += 2.0f) {
        CAPTURE(end);
        Field f(make_flat_map(100, 100));
        f.put({0, 50, 0}, {end, 50.5f, 3});
        f.build();
        for (const float x : {2.0f, 5.0f, 10.0f}) {
            const Vec3 from = f.at(x, 49), to = f.at(x + 1.0f, 52);
            const auto path = f.navigation->find_path_start({from, to});
            REQUIRE(path);
            const float left = flat(path->back(), to);
            CHECK((left == 0.0f || left >= 5.0f));
        }
    }
}

TEST_CASE("дальний путь обходит длинный окоп заранее, а не лезет через него") {
    Field f(make_flat_map(200, 200));
    f.dig({60, 100}, {200, 101}, -1.5f);
    f.build();
    const auto drops = [&](Vec3 at, const std::vector<Vec3>& path) {
        for (const Vec3& p : path) {
            for (float s = 0.0f; s < 1.0f; s += 0.002f) {
                if (f.at(at.x + (p.x - at.x) * s, at.y + (p.y - at.y) * s).z < -1.0f) return true;
            }
            at = p;
        }
        return false;
    };
    for (float y = 62.0f; y < 78.0f; y += 2.0f) {
        CAPTURE(y);
        Vec3 at = f.at(72, y);
        const Vec3 to = f.at(72, 170);
        const auto whole = f.navigation->find_path({at, to});
        REQUIRE(whole);
        REQUIRE_FALSE(drops(at, *whole));
        for (int i = 0; i < 20 && flat(at, to) > 0.0f; ++i) {
            const auto path = f.navigation->find_path_start({at, to});
            REQUIRE(path);
            CHECK_FALSE(drops(at, *path));
            at = path->back();
        }
        CHECK(flat(at, to) == 0.0f);
    }
}
