#include "callsign/terrain/terrain.hpp"

#include <cmath>
#include <cstdint>
#include <limits>
#include <random>
#include <stdexcept>
#include <vector>

#include "callsign/data/loader.hpp"
#include "doctest/doctest.h"

using namespace callsign;

// Все ожидаемые числа в первых проверках посчитаны вручную, расчёт написан рядом.

namespace {

const BodyShapes& body() {
    static const BodyShapes shapes = make_data()->load_catalog(CALLSIGN_DATA_DIR).body;
    return shapes;
}

MapDesc flat(int tile_cells = 100, int tiles_x = 2, int tiles_y = 1) {
    MapDesc map;
    map.tile_cells = tile_cells;
    map.tiles_x = tiles_x;
    map.tiles_y = tiles_y;
    const auto cells = static_cast<std::size_t>(tile_cells * tile_cells);
    for (int y = 0; y < tiles_y; ++y) {
        for (int x = 0; x < tiles_x; ++x) map.tiles.push_back({x, y, std::vector<float>(cells, 0.0f)});
    }
    return map;
}

float& cell(MapDesc& map, int x, int y) {
    const int side = map.tile_cells;
    return map.tiles[static_cast<std::size_t>(y / side * map.tiles_x + x / side)]
        .heights[static_cast<std::size_t>(y % side * side + x % side)];
}

// Полоса [x0, x1) метров во всю глубину карты.
void strip(MapDesc& map, float x0, float x1, float height) {
    for (int y = 0; y < map.tile_cells * map.tiles_y; ++y) {
        for (int x = static_cast<int>(x0 / map.cell_m); x < static_cast<int>(x1 / map.cell_m); ++x) cell(map, x, y) = height;
    }
}

// Окоп поперёк карты: бруствер [40, 41), площадка 25 см, ров [41.25, 42). Боец стоит в середине рва, x = 41.625.
MapDesc trench(float depth, float parapet) {
    MapDesc map = flat();
    strip(map, 40.0f, 41.0f, parapet);
    strip(map, 41.25f, 42.0f, -depth);
    return map;
}

Pose pose(const Terrain& terrain, float x, Stance stance, bool exposed) {
    Pose p;
    p.position = {x, 10.1f, terrain.height_at({x, 10.1f})};
    p.stance = stance;
    p.exposed = exposed;
    return p;
}

bool sees(const Terrain& terrain, Vec3 from, Vec3 to) { return terrain.visibility({from, to, RayKind::Sight}).visible; }
bool flies(const Terrain& terrain, Vec3 from, Vec3 to) { return terrain.visibility({from, to, RayKind::Bullet}).visible; }

void check_point(Vec3 got, Vec3 expected) {
    CHECK(std::abs(got.x - expected.x) < 0.002f);
    CHECK(std::abs(got.y - expected.y) < 0.002f);
    CHECK(std::abs(got.z - expected.z) < 0.002f);
}

}  // namespace

TEST_CASE("высота: у клетки одна высота до самой границы, за краем высота ближайшей клетки") {
    MapDesc map = flat();
    strip(map, 10.0f, 10.25f, 0.55f);
    cell(map, 199, 99) = 3.0f;
    const auto terrain = make_terrain(map);
    CHECK(terrain->height_at({9.99f, 5.0f}) == 0.0f);
    CHECK(terrain->height_at({10.0f, 5.0f}) == 0.55f);
    CHECK(terrain->height_at({10.24f, 5.0f}) == 0.55f);
    CHECK(terrain->height_at({10.25f, 5.0f}) == 0.0f);
    CHECK(terrain->height_at({500.0f, 500.0f}) == 3.0f);
    CHECK(terrain->contains({0.0f, 0.0f}));
    CHECK(terrain->contains({49.9f, 24.9f}));
    CHECK_FALSE(terrain->contains({50.0f, 1.0f}));
    CHECK_FALSE(terrain->contains({1.0f, 25.0f}));
    CHECK_FALSE(terrain->contains({-0.1f, 1.0f}));
}

TEST_CASE("ровное поле: всё видно, луч вдоль земли проходит, луч в землю упирается в неё") {
    const auto terrain = make_terrain(flat());
    CHECK(sees(*terrain, {1, 1, 1.5f}, {49, 24, 0.0f}));
    CHECK(sees(*terrain, {1, 1, 0}, {49, 24, 0}));
    // С высоты 1 до -1 на пути от x=1 до x=5: ноль ровно посередине, x=3.
    const auto hit = terrain->visibility({{1, 5, 1}, {5, 5, -1}});
    CHECK_FALSE(hit.visible);
    CHECK(hit.blocker == Blocker::Ground);
    CHECK(hit.material == Material::Soil);
    check_point(hit.blocked_at, {3, 5, 0});
    // Отвесно вниз.
    check_point(terrain->visibility({{3, 5, 9}, {3, 5, -9}}).blocked_at, {3, 5, 0});
}

TEST_CASE("бруствер закрывает ровно то, что ниже линии взгляда") {
    MapDesc map = flat();
    strip(map, 10.0f, 11.0f, 0.55f);
    const auto terrain = make_terrain(map);
    // Глаз x=5, z=1. Луч опускается, поэтому решает дальний край бруствера, x=11, это 0,6 пути до x=15.
    // 1 + (z - 1) * 0,6 = 0,55  ->  граница z = 0,25.
    const Vec3 eye{5, 5.1f, 1};
    CHECK(sees(*terrain, eye, {15, 5.1f, 0.26f}));
    CHECK(sees(*terrain, eye, {15, 5.1f, 0.25f}));
    CHECK_FALSE(sees(*terrain, eye, {15, 5.1f, 0.24f}));
    // До z=0,24 луч теряет 0,076 м на метр и опускается до 0,55 через 5,921 м.
    check_point(terrain->visibility({eye, {15, 5.1f, 0.24f}}).blocked_at, {10.921f, 5.1f, 0.55f});
    // Ниже верха луч упирается в отвесную стенку: сюда в x=10, обратно в x=11.
    check_point(terrain->visibility({{5, 5.1f, 0.5f}, {15, 5.1f, 0.5f}}).blocked_at, {10, 5.1f, 0.5f});
    check_point(terrain->visibility({{15, 5.1f, 0.5f}, {5, 5.1f, 0.5f}}).blocked_at, {11, 5.1f, 0.5f});
    // Пуля по земле летит так же, как взгляд.
    CHECK(flies(*terrain, eye, {15, 5.1f, 0.26f}));
    CHECK_FALSE(flies(*terrain, eye, {15, 5.1f, 0.24f}));
}

TEST_CASE("окоп 110 см с бруствером 55 см: стоящий скрыт издалека, вблизи видна макушка") {
    const auto terrain = make_terrain(trench(1.10f, 0.55f));
    const auto watcher = [&](float away) { return eye_position(body(), pose(*terrain, 41.625f - away, Stance::Standing, true)); };
    const Pose hidden = pose(*terrain, 41.625f, Stance::Standing, false);
    const Pose up = pose(*terrain, 41.625f, Stance::Standing, true);
    // Макушка: -1,10 + 1,63 = 0,53. Глаз врага 1,72. Дальний край бруствера в 0,625 м от бойца.
    // Высота луча над краем 0,53 + 1,19 * 0,625 / D. Она равна 0,55 при D = 37,2 м.
    CHECK_FALSE(sees(*terrain, watcher(40.0f), top_position(body(), hidden)));
    CHECK(sees(*terrain, watcher(35.0f), top_position(body(), hidden)));
    // Глаза: -1,10 + 1,50 = 0,40. Граница: 0,40 + 1,32 * 0,625 / D = 0,55, D = 5,5 м.
    CHECK_FALSE(sees(*terrain, watcher(6.0f), eye_position(body(), hidden)));
    CHECK(sees(*terrain, watcher(5.0f), eye_position(body(), hidden)));
    // Поднялся: глаз на 0,62, ствол на 0,58. Видит и стреляет поверх, и его видно.
    CHECK(sees(*terrain, eye_position(body(), up), watcher(40.0f)));
    CHECK(flies(*terrain, muzzle_position(body(), up), watcher(40.0f)));
    CHECK(sees(*terrain, watcher(40.0f), eye_position(body(), up)));
    // Вдоль рва бруствер не помогает.
    CHECK(sees(*terrain, {41.6f, 24.0f, 0.4f}, eye_position(body(), hidden)));
}

TEST_CASE("недорытый ход 60 см с бруствером 45 см: стоя видно, пригнувшись нет") {
    const auto terrain = make_terrain(trench(0.60f, 0.45f));
    const Vec3 enemy = eye_position(body(), pose(*terrain, 1.625f, Stance::Standing, true));
    // Стоя: -0,60 + 1,63 = 1,03, выше бруствера. Пригнувшись: 0,38 + 1,34 * 0,625 / 40 = 0,40, ниже 0,45.
    CHECK(sees(*terrain, enemy, top_position(body(), pose(*terrain, 41.625f, Stance::Standing, false))));
    CHECK_FALSE(sees(*terrain, enemy, top_position(body(), pose(*terrain, 41.625f, Stance::Crouching, false))));
}

TEST_CASE("лощина прячет того, кто на дне, пока враг не подошёл к краю") {
    MapDesc map = flat();
    strip(map, 20.0f, 30.0f, -2.0f);
    const auto terrain = make_terrain(map);
    // Макушка стоящего на дне, x=25: -2 + 1,85 = -0,15. Край лощины x=20, до него 5 м.
    // Глаз 1,72 в D метрах: -0,15 + 1,87 * 5 / D = 0 при D = 62,3. Глаз лёжа 0,35: 0,5 * 5 / D = 0,15 при D = 16,7.
    const Vec3 top{25, 5.1f, -0.15f};
    CHECK(sees(*terrain, {1, 5.1f, 1.72f}, top));
    CHECK_FALSE(sees(*terrain, {7, 5.1f, 0.35f}, top));
    CHECK(sees(*terrain, {9, 5.1f, 0.35f}, top));
}

TEST_CASE("между клетками, которые касаются углами, щели нет, а мимо одного угла луч проходит") {
    MapDesc map = flat();
    for (int i = 0; i < 20; ++i) cell(map, 20 + i, 39 - i) = 2.0f;  // косой вал толщиной в клетку
    const auto terrain = make_terrain(map);
    // Луч идёт ровно через общий угол двух столбиков, x = y = 7,5.
    CHECK_FALSE(sees(*terrain, {5, 5, 1}, {10, 10, 1}));
    CHECK_FALSE(sees(*terrain, {10, 10, 1}, {5, 5, 1}));
    check_point(terrain->visibility({{5, 5, 1}, {10, 10, 1}}).blocked_at, {7.5f, 7.5f, 1});

    MapDesc joint = flat();  // общий угол в 2,5 м, вокруг ровно
    cell(joint, 10, 9) = 2.0f;
    cell(joint, 9, 10) = 2.0f;
    CHECK_FALSE(sees(*make_terrain(joint), {2, 2, 1}, {3, 3, 1}));
    CHECK_FALSE(sees(*make_terrain(joint), {3, 3, 1}, {2, 2, 1}));

    MapDesc single = flat();
    cell(single, 20, 19) = 2.0f;  // клетка [5, 5.25) x [4.75, 5), касается диагонали одним углом
    CHECK(sees(*make_terrain(single), {4, 4, 1}, {6, 6, 1}));
}

TEST_CASE("препятствие: чем закрыто, где, и что бывает раньше") {
    MapDesc map = flat();
    map.obstacles.push_back({{10, 4, 0}, {10.5f, 6, 2}, Material::Brick});
    map.obstacles.push_back({{20, 4, 0}, {20.5f, 6, 2}, Material::Wood});
    strip(map, 30.0f, 31.0f, 2.0f);
    const auto terrain = make_terrain(map);

    const auto there = terrain->visibility({{5, 5, 1}, {40, 5, 1}});
    CHECK(there.blocker == Blocker::Obstacle);
    CHECK(there.material == Material::Brick);
    check_point(there.blocked_at, {10, 5, 1});

    const auto middle = terrain->visibility({{25, 5, 1}, {5, 5, 1}});
    CHECK(middle.material == Material::Wood);
    check_point(middle.blocked_at, {20.5f, 5, 1});

    const auto back = terrain->visibility({{40, 5, 1}, {5, 5, 1}});
    CHECK(back.blocker == Blocker::Ground);
    check_point(back.blocked_at, {31, 5, 1});

    CHECK(sees(*terrain, {5, 5, 2.5f}, {40, 5, 2.5f}));  // поверх
    CHECK(sees(*terrain, {5, 7, 1}, {25, 7, 1}));        // сбоку
    // Сверху наискось: z = 3 - 0,2 * (x - 5), верх 2 луч достаёт в x = 10, дальше внутрь: упёрся.
    CHECK_FALSE(sees(*terrain, {5, 5, 3}, {15, 5, 1}));
    CHECK(sees(*terrain, {5, 5, 3.2f}, {15, 5, 1.2f}));  // над дальним краем x=10,5 высота 2,1
}

TEST_CASE("из двух препятствий рядом отвечает ближнее, в каком бы порядке их ни записали") {
    MapDesc map = flat();
    map.obstacles.push_back({{11, 4, 0}, {11.2f, 6, 2}, Material::Wood});
    map.obstacles.push_back({{10.5f, 4, 0}, {10.7f, 6, 2}, Material::Brick});
    const auto terrain = make_terrain(map);
    CHECK(terrain->visibility({{10.1f, 5, 1}, {12, 5, 1}}).material == Material::Brick);
    CHECK(terrain->visibility({{12, 5, 1}, {10.1f, 5, 1}}).material == Material::Wood);
}

TEST_CASE("листва закрывает взгляд, но не пулю") {
    MapDesc map = flat();
    map.obstacles.push_back({{10, 0, 0}, {12, 25, 4}, Material::Foliage});
    map.obstacles.push_back({{15, 0, 0}, {16, 25, 4}, Material::Concrete});
    const auto terrain = make_terrain(map);
    const auto sight = terrain->visibility({{5, 5, 1}, {20, 5, 1}, RayKind::Sight});
    CHECK(sight.material == Material::Foliage);
    check_point(sight.blocked_at, {10, 5, 1});
    // Для пули первое, что её останавливает, это бетон за листвой.
    const auto bullet = terrain->visibility({{5, 5, 1}, {20, 5, 1}, RayKind::Bullet});
    CHECK_FALSE(bullet.visible);
    CHECK(bullet.material == Material::Concrete);
    check_point(bullet.blocked_at, {15, 5, 1});
    CHECK(flies(*terrain, {5, 5, 1}, {14, 5, 1}));
    // Внутри листвы не видно ничего, и наружу тоже.
    CHECK_FALSE(sees(*terrain, {11, 5, 1}, {5, 5, 1}));
    CHECK_FALSE(sees(*terrain, {11, 5, 1}, {11, 6, 1}));
}

TEST_CASE("две коробки встык: сквозь шов не видно, а скользить по верху можно") {
    MapDesc map = flat();
    map.obstacles.push_back({{10, 4, 0}, {11, 5, 1}, Material::Brick});
    map.obstacles.push_back({{10, 5, 0}, {11, 6, 1}, Material::Brick});
    const auto terrain = make_terrain(map);
    CHECK_FALSE(sees(*terrain, {5, 5, 0.5f}, {15, 5, 0.5f}));
    CHECK_FALSE(sees(*terrain, {5, 4, 0.5f}, {15, 6, 0.5f}));
    CHECK(sees(*terrain, {5, 5, 1}, {15, 5, 1}));
}

TEST_CASE("перекрытие над окопом: есть под ним, нет рядом, на нём и под листвой") {
    MapDesc map = trench(1.10f, 0.55f);
    map.obstacles.push_back({{41, 8, 0}, {42.25f, 11, 0.3f}, Material::Wood});
    map.obstacles.push_back({{5, 5, 2}, {8, 8, 5}, Material::Foliage});
    const auto terrain = make_terrain(map);
    CHECK(terrain->has_overhead_cover({41.6f, 10, -1.1f}));
    CHECK_FALSE(terrain->has_overhead_cover({41.6f, 12, -1.1f}));
    CHECK_FALSE(terrain->has_overhead_cover({41.6f, 10, 0.3f}));
    CHECK_FALSE(terrain->has_overhead_cover({6, 6, 0}));
    CHECK_FALSE(terrain->has_overhead_cover({-5, 6, 0}));
    // Сверху в щель не попасть, вдоль рва можно.
    CHECK_FALSE(flies(*terrain, {41.6f, 10, 30}, {41.6f, 10, -1.0f}));
    CHECK(flies(*terrain, {41.6f, 20, -0.5f}, {41.6f, 10, -0.5f}));
}

TEST_CASE("от места попадания можно смотреть дальше: точка не внутри земли") {
    MapDesc map = flat();
    strip(map, 10.0f, 11.0f, 0.55f);
    const auto terrain = make_terrain(map);
    const Vec3 side = terrain->visibility({{5, 5, 0.3f}, {15, 5, 0.3f}}).blocked_at;
    CHECK(side.x < 10.0f);
    CHECK(sees(*terrain, side, {2, 8, 1}));
    CHECK_FALSE(sees(*terrain, side, {15, 5, 0.3f}));
    const Vec3 top = terrain->visibility({{9, 5, 5}, {10.5f, 5, 0}}).blocked_at;  // верх в x = 10,335
    CHECK(sees(*terrain, top, {15, 5, 1}));
}

TEST_CASE("луч, который начался внутри земли или препятствия, дальше не идёт") {
    MapDesc map = flat();
    map.obstacles.push_back({{10, 4, 0}, {12, 6, 2}, Material::Metal});
    const auto terrain = make_terrain(map);
    const auto buried = terrain->visibility({{5, 5, -1}, {6, 5, 3}});
    CHECK(buried.blocker == Blocker::Ground);
    CHECK(buried.blocked_at == Vec3{5, 5, -1});
    const auto inside = terrain->visibility({{11, 5, 1}, {20, 5, 1}});
    CHECK(inside.blocker == Blocker::Obstacle);
    CHECK(inside.blocked_at == Vec3{11, 5, 1});
    // Точка сама с собой.
    CHECK(sees(*terrain, {5, 5, 1}, {5, 5, 1}));
    CHECK_FALSE(sees(*terrain, {5, 5, -1}, {5, 5, -1}));
    CHECK_FALSE(sees(*terrain, {11, 5, 1}, {11, 5, 1}));
}

TEST_CASE("за краем карты ничего не мешает, на карте луч проверяется как обычно") {
    MapDesc map = flat();
    strip(map, 10.0f, 11.0f, 3.0f);
    const auto terrain = make_terrain(map);
    CHECK(sees(*terrain, {-50, 5, 1}, {5, 5, 1}));
    CHECK_FALSE(sees(*terrain, {-50, 5, 1}, {20, 5, 1}));
    CHECK(sees(*terrain, {-50, -5, 1}, {100, -5, 1}));
    CHECK(sees(*terrain, {-50, 5, -1}, {-1, 5, -1}));
    // Мина издалека, 3 км: прилетает сверху и находит землю.
    const auto shell = terrain->visibility({{-3000, 5, 3025}, {26, 5, -1}, RayKind::Bullet});
    check_point(shell.blocked_at, {25, 5, 0});
}

TEST_CASE("стенка на самом краю карты: точка попадания отступает наружу") {
    MapDesc map = flat();
    strip(map, 0.0f, 0.25f, 3.0f);
    map.obstacles.push_back({{49, 0, 0}, {50, 5, 2}, Material::Brick});
    map.obstacles.push_back({{20, -1, 0}, {21, 1, 2}, Material::Brick});  // торчит за край
    const auto terrain = make_terrain(map);
    const auto ground_hit = terrain->visibility({{-5, 5, 1}, {5, 5, 1}});
    CHECK(ground_hit.blocker == Blocker::Ground);
    CHECK(ground_hit.blocked_at.x < 0.0f);
    check_point(ground_hit.blocked_at, {0, 5, 1});
    const Vec3 box = terrain->visibility({{55, 2, 1}, {40, 2, 1}}).blocked_at;
    CHECK(box.x > 50.0f);
    check_point(box, {50, 2, 1});
    const Vec3 cut = terrain->visibility({{20.5f, -5, 1}, {20.5f, 5, 1}}).blocked_at;
    CHECK(cut.y < 0.0f);
    check_point(cut, {20.5f, 0, 1});
    // От места попадания назад видно.
    CHECK(sees(*terrain, ground_hit.blocked_at, {-5, 5, 1}));
    CHECK(sees(*terrain, box, {55, 2, 1}));
}

TEST_CASE("луч входит на карту ровно через угол крайней клетки: точка попадания отступает по обеим осям") {
    MapDesc map = flat();
    cell(map, 5, 0) = 2.0f;  // [1.25, 1.5)
    cell(map, 6, 0) = 2.0f;  // [1.5, 1.75)
    const auto terrain = make_terrain(map);
    // y = 0 луч пересекает на 1/8 пути: x = 1,875 - 3 / 8 = 1,5, это угол между двумя клетками.
    const Vec3 hit = terrain->visibility({{1.875f, -0.75f, 1}, {-1.125f, 5.25f, 1}}).blocked_at;
    CHECK(hit.x > 1.5f);
    CHECK(hit.y < 0.0f);
    check_point(hit, {1.5f, 0, 1});
    CHECK(sees(*terrain, hit, hit));
}

TEST_CASE("луч в плоскости боковой стенки: граница принадлежит клетке и коробке, у которых она нижняя") {
    MapDesc map = flat();
    strip(map, 10.0f, 11.0f, 0.55f);
    map.obstacles.push_back({{20, 0, 0}, {21, 25, 2}, Material::Brick});
    const auto terrain = make_terrain(map);
    CHECK_FALSE(sees(*terrain, {10, 1, 0.3f}, {10, 20, 0.3f}));
    CHECK(sees(*terrain, {11, 1, 0.3f}, {11, 20, 0.3f}));
    CHECK_FALSE(sees(*terrain, {20, 1, 1}, {20, 20, 1}));
    CHECK(sees(*terrain, {21, 1, 1}, {21, 20, 1}));
}

TEST_CASE("ошибка в карте или точке не проходит молча") {
    const auto broken = [](auto change) {
        MapDesc map = flat(10, 2, 2);
        map.obstacles.push_back({{1, 1, 0}, {2, 2, 1}, Material::Wood});
        CHECK_NOTHROW(make_terrain(map));
        change(map);
        CHECK_THROWS_AS(make_terrain(map), std::invalid_argument);
    };
    const float nan = std::numeric_limits<float>::quiet_NaN();
    broken([](MapDesc& m) { m.cell_m = 0.0f; });
    broken([](MapDesc& m) { m.tiles_x = 0; });
    broken([](MapDesc& m) { m.tiles.pop_back(); });
    broken([](MapDesc& m) { std::swap(m.tiles[0], m.tiles[1]); });
    broken([](MapDesc& m) { m.tiles[3].heights.pop_back(); });
    broken([&](MapDesc& m) { m.tiles[3].heights[5] = nan; });
    broken([&](MapDesc& m) { m.obstacles[0].max.z = nan; });
    broken([](MapDesc& m) { m.obstacles[0].max.x = 1.0f; });
    broken([](MapDesc& m) { m.obstacles[0] = {{90, 90, 0}, {91, 91, 1}, Material::Wood}; });

    const auto terrain = make_terrain(flat());
    CHECK_THROWS_AS(terrain->visibility({{nan, 0, 0}, {1, 1, 1}}), std::invalid_argument);
    CHECK_THROWS_AS(terrain->height_at({nan, 0}), std::invalid_argument);
    CHECK_THROWS_AS(terrain->has_overhead_cover({0, 0, nan}), std::invalid_argument);
    CHECK_FALSE(terrain->contains({nan, 0}));
}

namespace {

struct Dice {
    std::mt19937 engine{7};
    // Шаг 1/16 м: лучи часто попадают ровно в границы и углы клеток.
    float coarse(int low, int high) {
        return static_cast<float>(low * 16 + static_cast<int>(engine() % static_cast<unsigned>((high - low) * 16 + 1))) / 16.0f;
    }
    float fine(float low, float high) { return low + (high - low) * static_cast<float>(engine() % 1000003u) / 1000003.0f; }
};

// Холмы, ямы и коробки 20x20 м.
MapDesc rough(int tile_cells) {
    Dice dice;
    MapDesc map = flat(tile_cells, 80 / tile_cells, 80 / tile_cells);
    for (int y = 0; y < 80; ++y) {
        for (int x = 0; x < 80; ++x) cell(map, x, y) = dice.engine() % 8 == 0 ? dice.fine(-1, 2) : dice.fine(0, 0.3f);
    }
    for (int i = 0; i < 12; ++i) {
        const Vec3 corner{dice.coarse(0, 18), dice.coarse(0, 18), dice.coarse(0, 1)};
        map.obstacles.push_back({corner, corner + Vec3{dice.fine(0.1f, 2), dice.fine(0.1f, 2), dice.fine(0.1f, 2)},
                                 i % 3 == 0 ? Material::Foliage : Material::Wood});
    }
    return map;
}

// Лучи: половина по круглым числам, половина по любым, часть за край карты.
VisibilityQuery random_ray(Dice& dice, int i) {
    const auto point = [&] {
        return i % 2 == 0 ? Vec3{dice.coarse(-2, 22), dice.coarse(-2, 22), dice.coarse(0, 2)}
                          : Vec3{dice.fine(-2, 22), dice.fine(-2, 22), dice.fine(0, 2)};
    };
    const Vec3 from = point();
    return {from, point(), i % 3 == 0 ? RayKind::Bullet : RayKind::Sight};
}

}  // namespace

TEST_CASE("карта из участков любого размера отвечает одинаково") {
    const auto whole = make_terrain(rough(80));
    const auto tiles = make_terrain(rough(8));
    const auto uneven = make_terrain(rough(16));
    Dice dice;
    for (int i = 0; i < 5000; ++i) {
        const auto query = random_ray(dice, i);
        const auto expected = whole->visibility(query);
        for (const Terrain* other : {tiles.get(), uneven.get()}) {
            const auto got = other->visibility(query);
            REQUIRE(got.visible == expected.visible);
            REQUIRE(got.blocker == expected.blocker);
            REQUIRE(got.blocked_at == expected.blocked_at);
        }
    }
}

TEST_CASE("случайные лучи: ответ совпадает с проверкой луча по точкам и не зависит от направления") {
    const MapDesc map = rough(80);
    const auto terrain = make_terrain(map);
    // Точка внутри твёрдого, и до любой его грани не меньше deep: касание граней не считается.
    const auto solid = [&](Vec3 p, RayKind kind, float deep) {
        if (!terrain->contains(ground(p))) return false;
        bool under = true;
        for (const Vec2 side : {Vec2{-deep, -deep}, Vec2{-deep, deep}, Vec2{deep, -deep}, Vec2{deep, deep}}) {
            under = under && p.z < terrain->height_at({p.x + side.x, p.y + side.y}) - deep;
        }
        if (under) return true;
        for (const Obstacle& o : map.obstacles) {
            if (kind == RayKind::Bullet && o.material == Material::Foliage) continue;
            if (p.x > o.min.x + deep && p.x < o.max.x - deep && p.y > o.min.y + deep && p.y < o.max.y - deep &&
                p.z > o.min.z + deep && p.z < o.max.z - deep) {
                return true;
            }
        }
        return false;
    };
    Dice dice;
    int blocked = 0;
    for (int i = 0; i < 3000; ++i) {
        CAPTURE(i);
        const auto query = random_ray(dice, i);
        const auto got = terrain->visibility(query);
        const Vec3 way = query.to - query.from;
        const float whole = length(way);
        const float reach = got.visible ? whole : length(got.blocked_at - query.from);
        blocked += got.visible ? 0 : 1;

        bool free_before = true;
        for (float s = 0.0f; s < reach - 0.01f; s += 0.02f) {
            const Vec3 p = query.from + way * (s / whole);
            free_before = free_before && !solid(p, query.ray, 0.001f);
        }
        REQUIRE(free_before);
        if (!got.visible) {
            bool solid_after = false;
            for (float s = reach - 0.005f; s < reach + 0.01f; s += 0.0001f) {
                solid_after = solid_after || solid(query.from + way * (s / whole), query.ray, 0.0f);
            }
            REQUIRE(solid_after);
        }
        REQUIRE(terrain->visibility({query.to, query.from, query.ray}).visible == got.visible);
    }
    // Проверка не пустая: есть и закрытые, и открытые лучи.
    CHECK(blocked > 300);
    CHECK(blocked < 2700);
}

TEST_CASE("случайные лучи: точка попадания никогда не внутри твёрдого") {
    const auto terrain = make_terrain(rough(80));
    Dice dice;
    int checked = 0;
    for (int i = 0; i < 5000; ++i) {
        CAPTURE(i);
        const auto query = random_ray(dice, i);
        const auto got = terrain->visibility(query);
        if (got.visible || got.blocked_at == query.from) continue;  // начался внутри твёрдого
        ++checked;
        REQUIRE(terrain->visibility({got.blocked_at, got.blocked_at, query.ray}).visible);
    }
    CHECK(checked > 1000);
}
