#include <algorithm>
#include <limits>
#include <vector>

#include "callsign/contracts/digest.hpp"
#include "callsign/contracts/parts.hpp"
#include "doctest/doctest.h"

using namespace callsign;

namespace {

std::vector<Body> scattered(std::uint32_t count, float size) {
    Random random(5, count);
    std::vector<Body> bodies;
    for (std::uint32_t i = 0; i < count; ++i) {
        Body body;
        body.id = {i};
        body.pose.position = {random.between(-size, size), random.between(-size, size), 0.0f};
        bodies.push_back(body);
    }
    return bodies;
}

std::uint64_t digest_of(const auto& value) {
    Digest d;
    d.all(value);
    return d.value();
}

}  // namespace

TEST_CASE("SpatialIndex находит ровно тех же, что и полный перебор") {
    for (const float size : {0.0f, 50.0f, 100000.0f}) {
        const auto bodies = scattered(300, size);
        SpatialIndex index;
        index.rebuild(bodies, 10.0f);
        for (const float radius : {0.0f, 3.0f, 25.0f, 1e6f, std::numeric_limits<float>::infinity()}) {
            for (std::size_t i = 0; i < bodies.size(); i += 17) {
                const Vec2 center = ground(bodies[i].pose.position);
                std::vector<std::uint32_t> expected, found;
                for (const Body& body : bodies) {
                    const float dx = body.pose.position.x - center.x, dy = body.pose.position.y - center.y;
                    if (dx * dx + dy * dy <= radius * radius) expected.push_back(body.id.value);
                }
                index.for_each_near(center, radius, [&](FighterId id) { found.push_back(id.value); });
                std::sort(found.begin(), found.end());
                CHECK(found == expected);
            }
        }
    }
}

TEST_CASE("SpatialIndex: никого нет, центр далеко, плохой радиус") {
    SpatialIndex index;
    int visits = 0;
    const auto count = [&](FighterId) { ++visits; };
    index.for_each_near({0, 0}, 10.0f, count);
    index.rebuild({}, 10.0f);
    index.for_each_near({0, 0}, 10.0f, count);
    index.rebuild(scattered(10, 5.0f), 10.0f);
    index.for_each_near({1e9f, -1e9f}, 10.0f, count);
    index.for_each_near({0, 0}, -1.0f, count);
    CHECK(visits == 0);
}

TEST_CASE("отпечаток замечает перемену в глубине") {
    Mind mind;
    mind.knowledge.threats.emplace_back();
    const auto before = digest_of(mind);
    CHECK(digest_of(mind) == before);
    mind.knowledge.threats[0].time_to_react_s = 0.0f;
    const auto with_time = digest_of(mind);
    CHECK(with_time != before);
    mind.knowledge.threats[0].time_to_react_s = 1.0f;
    CHECK(digest_of(mind) != with_time);
}

TEST_CASE("ровная карта делится на участки") {
    const MapDesc map = make_flat_map(100.0f, 60.0f);
    CHECK(map.tiles_x == 4);
    CHECK(map.tiles_y == 3);
    CHECK(map.tiles.size() == 12);
    CHECK(map.width_m() == 100.0f);
    CHECK(map.depth_m() == 75.0f);
    CHECK_THROWS_AS(make_flat_map(0.0f, 10.0f), std::invalid_argument);
}

TEST_CASE("незаданный параметр это ошибка, а не ноль") {
    ParameterTable table;
    table.set("скорость", {1.5, 1.0, 2.0, Provenance::Provisional, "для проверки"});
    CHECK(table.at("скорость").value == 1.5);
    CHECK_THROWS_AS(table.at("дальность"), std::out_of_range);
}

TEST_CASE("DataError называет файл и строку") {
    const DataError error("weapons.toml", 12, "нет источника");
    CHECK(std::string(error.what()) == "weapons.toml:12: нет источника");
}
