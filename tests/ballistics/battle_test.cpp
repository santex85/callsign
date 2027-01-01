#include <algorithm>
#include <chrono>
#include <string>

#include "range.hpp"

using namespace range;

namespace {

struct Measure {
    std::uint64_t digest = 0;
    std::size_t shots = 0;
    double mean_ms = 0.0;
    double worst_ms = 0.0;
};

// Обе стороны стреляют по 100 выстрелов в минуту на человека, раз в две секунды падает мина, раз в секунду летит граната.
// Такого плотного огня в настоящем бою не будет: это верхняя граница.
Measure big_battle(std::uint32_t side, int seconds) {
    const MapDesc map = make_data()->load_map(std::filesystem::path(CALLSIGN_DATA_DIR) / "maps" / "prototype.toml");
    Range field(map, catalog(), 7);
    Random random(7, 1);
    for (std::uint32_t i = 0; i < 2 * side; ++i) {
        const bool ours = i < side;
        const float x = random.between(2, 98), y = ours ? random.between(2, 45) : random.between(55, 98);
        field.add({x, y, field.terrain->height_at({x, y})}, static_cast<Stance>(i % 3), i % 2 == 0, ours ? 1.57f : -1.57f,
                  ours ? Side::Ours : Side::Theirs);
    }
    Measure result;
    for (int tick = 0; tick < seconds * 20; ++tick) {
        std::vector<Launch> launches;
        for (const Body& body : field.bodies) {
            if ((static_cast<std::uint32_t>(tick) + body.id.value) % 12 != 0) continue;
            const std::uint32_t enemy = (body.id.value + side + random.next() % side) % (2 * side);
            const Body& target = field.bodies[body.side == field.bodies[enemy].side ? (enemy + side) % (2 * side) : enemy];
            launches.push_back({body.id, weapon("АК-74"), muzzle_position(catalog().body, body.pose),
                                top_position(catalog().body, target.pose), 0.01f});
        }
        result.shots += launches.size();
        const Vec3 place{random.between(5, 95), random.between(5, 95), 0};
        if (tick % 40 == 0) launches.push_back({std::nullopt, weapon("82-мм миномёт"), {50, 1200, 0}, place, 0.0f});
        if (tick % 20 == 0) launches.push_back({FighterId{0}, weapon("Ф-1"), place + Vec3{0, 0, 1.5f}, place + Vec3{20, 0, 0}, 0.0f});
        const auto start = std::chrono::steady_clock::now();
        field.step(std::move(launches));
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
        result.mean_ms += ms / (seconds * 20);
        result.worst_ms = std::max(result.worst_ms, ms);
    }
    result.digest = field.digest();
    return result;
}

}  // namespace

TEST_CASE("бой 100 на 100 повторяется до бита, время шага печатается") {
    const Measure first = big_battle(100, 60), second = big_battle(100, 60);
    CHECK(first.digest == second.digest);
    CHECK(first.shots == 20000);
    MESSAGE("баллистика, 100 на 100, 60 секунд боя, " << first.shots << " пуль: шаг в среднем " << std::min(first.mean_ms, second.mean_ms)
                                                      << " мс, самый долгий " << std::min(first.worst_ms, second.worst_ms)
                                                      << " мс, на шаг отведено 50 мс");
}

TEST_CASE("без оружия в каталоге часть создаётся, без числа называет оружие и число") {
    const auto terrain = make_terrain(make_flat_map(25, 25));
    CHECK(make_ballistics(*terrain, {}, {}));

    Catalog broken;
    broken.body = catalog().body;
    broken.weapons.push_back({"Ружьё", WeaponKind::SmallArm, {}});
    std::string message;
    try {
        make_ballistics(*terrain, broken, numbers());
    } catch (const std::out_of_range& error) {
        message = error.what();
    }
    CHECK(message == "Ружьё: нет параметра spread_mrad");
}
