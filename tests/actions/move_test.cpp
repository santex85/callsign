#include "yard.hpp"

using namespace yard;

TEST_CASE("бросок 30 метров из положения лёжа занимает столько же, сколько в источнике") {
    Yard y;
    y.body.pose.stance = Stance::Prone;
    const float took = y.run({ActionKind::MoveTo, {50, 50, 0}, Stance::Standing});
    CHECK(y.progress.phase == ActionPhase::Done);
    CHECK(y.body.pose.position == Vec3{50, 50, 0});
    CHECK(took == doctest::Approx(8.2f).epsilon(0.03));
    CHECK(y.body.pose.stance == Stance::Standing);
}

TEST_CASE("бегом быстрее, чем пригнувшись, а ползком медленнее всего") {
    const auto time = [](Stance stance) {
        Yard y;
        y.body.pose.stance = stance;
        return y.run({ActionKind::MoveTo, {50, 25, 0}, stance});
    };
    CHECK(time(Stance::Standing) < time(Stance::Crouching) / 2);
    CHECK(time(Stance::Crouching) < time(Stance::Prone) / 2);
}

TEST_CASE("усталость и рана ноги замедляют, рана ноги сильнее раны руки") {
    const auto time = [](float fatigue, std::vector<Wound> wounds) {
        Yard y;
        y.state.fatigue = fatigue;
        y.state.wounds = std::move(wounds);
        return y.run({ActionKind::MoveTo, {50, 60, 0}, Stance::Crouching});
    };
    const float fresh = time(0, {});
    // 30 часов без сна это усталость около 0,3: по источнику минус 3% пути.
    CHECK(time(0.3f, {}) == doctest::Approx(fresh / 0.97f).epsilon(0.005));
    const float arm = time(0, {{BodyRegion::Arm, 0.5f, 0.3f}}), leg = time(0, {{BodyRegion::Leg, 0.5f, 0.3f}});
    CHECK(fresh < arm);
    CHECK(arm < leg);
    CHECK(time(0, {{BodyRegion::Leg, 0.5f, 0.0f}}) < leg);  // перевязанная мешает меньше
}

TEST_CASE("идёт по точкам пути и не рвётся сквозь препятствие") {
    MapDesc map = make_flat_map(100, 100);
    map.obstacles.push_back({{45, 30, 0}, {55, 31, 2}, Material::Brick});
    Yard around(map);
    around.guide.route = std::vector<Vec3>{{56, 29, 0}, {56, 32, 0}, {50, 40, 0}};
    bool inside = false;
    around.run({ActionKind::MoveTo, {50, 40, 0}, Stance::Standing}, 60, [&] {
        const Vec3 p = around.body.pose.position;
        inside = inside || (p.x > 45 && p.x < 55 && p.y > 30 && p.y < 31);
    });
    CHECK(around.progress.phase == ActionPhase::Done);
    CHECK_FALSE(inside);
    CHECK(around.guide.asked == 1);

    Yard straight(map);
    straight.run({ActionKind::MoveTo, {50, 40, 0}, Stance::Standing});
    CHECK(straight.progress.phase == ActionPhase::Failed);
    CHECK(straight.body.pose.position.y < 30.0f);
}

TEST_CASE("пройти нельзя: не удалось сразу, боец стоит на месте") {
    Yard y;
    y.guide.blocked = true;
    CHECK(y.run({ActionKind::MoveTo, {50, 40, 0}, Stance::Standing}) == doctest::Approx(0.05));
    CHECK(y.progress.phase == ActionPhase::Failed);
    CHECK(y.body.pose.position == Vec3{50, 20, 0});
}

TEST_CASE("из окопа вылезает со временем, а не перелетает через стенку") {
    Yard y(trench_map());
    y.body.pose.position = kPost;
    float fastest = 0;
    bool below = false;
    const float took = y.run({ActionKind::MoveTo, {50, 30, 0}, Stance::Standing}, 60, [&] {
        fastest = std::max(fastest, y.moved / y.clock.dt());
        below = below || y.body.pose.position.z < y.terrain->height_at(ground(y.body.pose.position)) - 1e-4f;
    });
    CHECK(y.progress.phase == ActionPhase::Done);
    CHECK(y.body.pose.position == Vec3{50, 30, 0});
    CHECK_FALSE(below);
    CHECK(fastest < number("run_mps") * 1.1f);
    // 9,5 м бегом и 1,65 м вверх.
    CHECK(took == doctest::Approx(9.5f / number("run_mps") + 1.65f / number("climb_mps")).epsilon(0.1));

    // Обратно спрыгивает: быстрее, чем вылезал.
    const float back = y.run({ActionKind::MoveTo, kPost, Stance::Standing});
    CHECK(y.body.pose.position == kPost);
    CHECK(back < took);
}

TEST_CASE("прервали на стенке: сползает на дно") {
    Yard y(trench_map());
    y.body.pose.position = kPost;
    y.order({ActionKind::MoveTo, {50, 30, 0}, Stance::Standing});
    y.wait_for(1.0f);
    CHECK(y.body.pose.position.z > -1.0f);
    CHECK(y.body.pose.position.y < 21.0f);
    y.order({ActionKind::Wait, {}, {}});
    y.wait_for(1.0f);
    CHECK(y.body.pose.position.z == doctest::Approx(-1.1f));
}

TEST_CASE("слишком высокая стенка: не удалось") {
    MapDesc map = make_flat_map(100, 100);
    set_height(map, 0, 30, 100, 40, 3.0f);
    Yard y(map);
    y.run({ActionKind::MoveTo, {50, 35, 3}, Stance::Standing});
    CHECK(y.progress.phase == ActionPhase::Failed);
    CHECK(y.body.pose.position.z == 0.0f);
}

TEST_CASE("бежит лицом вперёд, сначала разворачивается") {
    Yard y;
    y.order({ActionKind::MoveTo, {50, 5, 0}, Stance::Standing});
    y.step();
    CHECK(y.moved == 0.0f);
    while (y.progress.phase == ActionPhase::Running) {
        y.step();
        if (y.moved > 0.0f) CHECK(std::sin(y.body.pose.facing_rad) < -0.45f);
    }
    CHECK(y.progress.phase == ActionPhase::Done);
}

TEST_CASE("шаги слышно, пока боец движется, бег дальше ползания") {
    const auto loudest = [](Stance stance) {
        Yard y;
        y.body.pose.stance = stance;
        y.run({ActionKind::MoveTo, {50, 23, 0}, stance});
        float radius = 0;
        for (const EventBody& e : y.events) radius = std::max(radius, std::get<Sound>(e).audible_radius_m);
        y.events.clear();
        y.order({ActionKind::Wait, {}, {}});
        y.wait_for(3);
        CHECK(y.events.empty());
        return radius;
    };
    CHECK(loudest(Stance::Standing) > loudest(Stance::Crouching));
    CHECK(loudest(Stance::Crouching) > loudest(Stance::Prone));
    CHECK(loudest(Stance::Prone) > 0);
}

TEST_CASE("новый приказ с почти той же целью путь не ищет заново, с другой ищет") {
    Yard y;
    y.order({ActionKind::MoveTo, {50, 60, 0}, Stance::Standing});
    y.wait_for(1);
    y.order({ActionKind::MoveTo, {50.5f, 60, 0}, Stance::Standing});
    y.wait_for(1);
    CHECK(y.guide.asked == 1);
    CHECK(y.progress.elapsed_s == doctest::Approx(2.0));
    y.order({ActionKind::MoveTo, {20, 60, 0}, Stance::Standing});
    y.step();
    CHECK(y.guide.asked == 2);
}

TEST_CASE("смена позы занимает время, вверх дольше, чем вниз") {
    Yard y;
    const float down = y.run({ActionKind::ChangeStance, {}, Stance::Prone});
    CHECK(y.body.pose.stance == Stance::Prone);
    const float up = y.run({ActionKind::ChangeStance, {}, Stance::Standing});
    CHECK(y.body.pose.stance == Stance::Standing);
    CHECK(down > 0.3f);
    CHECK(up > down);

    y.order({ActionKind::ChangeStance, {}, Stance::Prone});
    y.step();
    y.order({ActionKind::Wait, {}, {}});
    y.wait_for(5);
    CHECK(y.body.pose.stance == Stance::Standing);  // прервали раньше конца: не лёг
    CHECK(y.progress.phase == ActionPhase::Running);  // ожидание само не кончается
}
