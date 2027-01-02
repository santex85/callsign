#include "yard.hpp"

using namespace yard;

namespace {

struct InTrench : Yard {
    InTrench() : Yard(trench_map()) { body.pose.position = kPost; }
};

constexpr Vec3 kFar{50, 80, 0};

Wound cut(float severity = 0.15f) { return {BodyRegion::Arm, severity, severity}; }

}  // namespace

TEST_CASE("перезарядка: занимает время, патроны не берутся из ничего") {
    Yard y;
    y.body.loadout.rounds_loaded = 4;
    y.body.loadout.rounds_spare = 40;
    CHECK(y.run({ActionKind::Reload, {}, {}}) >= 5.0f);
    CHECK(y.progress.phase == ActionPhase::Done);
    CHECK(y.body.loadout.rounds_loaded == 30);
    CHECK(y.body.loadout.rounds_spare == 14);
    CHECK(y.count<Sound>([](const Sound& s) { return s.kind == SoundKind::Reload; }) == 1);

    y.body.loadout.rounds_loaded = 0;
    y.run({ActionKind::Reload, {}, {}});
    CHECK(y.body.loadout.rounds_loaded == 14);
    CHECK(y.body.loadout.rounds_spare == 0);
    CHECK(y.run({ActionKind::Reload, {}, {}}) < 0.1f);
    CHECK(y.progress.phase == ActionPhase::Failed);  // запаса больше нет
}

TEST_CASE("перезарядку прервали: магазин прежний") {
    Yard y;
    y.body.loadout.rounds_loaded = 4;
    y.order({ActionKind::Reload, {}, {}});
    y.wait_for(3);
    y.order({ActionKind::Wait, {}, {}});
    y.wait_for(10);
    CHECK(y.body.loadout.rounds_loaded == 4);
    CHECK(y.body.loadout.rounds_spare == 120);
}

TEST_CASE("под огнём перезаряжает дольше и иногда не с первого раза, в тишине всегда получается") {
    int failed = 0;
    for (std::uint64_t seed = 1; seed <= 200; ++seed) {
        Yard calm(make_flat_map(100, 100), seed), scared(make_flat_map(100, 100), seed);
        for (Yard* y : {&calm, &scared}) y->body.loadout.rounds_loaded = 0;
        scared.state.suppression = 1.0f;
        CHECK(calm.run({ActionKind::Reload, {}, {}}) < scared.run({ActionKind::Reload, {}, {}}));
        CHECK(calm.progress.phase == ActionPhase::Done);
        if (scared.progress.phase != ActionPhase::Failed) continue;
        ++failed;
        CHECK(scared.body.loadout.rounds_loaded == 0);
        CHECK(scared.body.loadout.rounds_spare == 120);
    }
    CHECK(failed > 200 * 0.2);
    CHECK(failed < 200 * 0.4);
}

TEST_CASE("высунувшийся сначала прячется, потом перезаряжает и перевязывает") {
    for (const ActionKind kind : {ActionKind::Reload, ActionKind::BandageSelf}) {
        InTrench y;
        y.body.pose.exposed = true;
        y.body.loadout.rounds_loaded = 0;
        y.state.wounds = {cut()};
        y.order({kind, {}, {}});
        y.wait_for(0.5f);
        CHECK_FALSE(y.body.pose.exposed);
        CHECK(y.progress.phase == ActionPhase::Running);
    }
}

TEST_CASE("перевязывает самую кровоточащую рану, бинт тратится") {
    Yard y;
    y.state.wounds = {cut(0.1f), {BodyRegion::Leg, 0.9f, 0.9f}, cut(0.2f)};
    CHECK(y.run({ActionKind::BandageSelf, {}, {}}) > 30.0f);
    CHECK(y.progress.phase == ActionPhase::Done);
    CHECK(y.body.loadout.bandages == 1);
    REQUIRE(y.events.size() == 1);
    const SelfAid aid = std::get<SelfAid>(y.events[0]);
    CHECK(aid.target == y.body.id);
    CHECK(aid.wound_index == 1);
    CHECK(aid.bleeding_stopped == doctest::Approx(0.6f));  // сильное кровотечение одной повязкой не остановить

    y.state.wounds = {cut()};
    y.run({ActionKind::BandageSelf, {}, {}});
    CHECK(std::get<SelfAid>(y.events[1]).bleeding_stopped == doctest::Approx(0.15f));  // слабое целиком
    CHECK(y.body.loadout.bandages == 0);
    y.run({ActionKind::BandageSelf, {}, {}});
    CHECK(y.progress.phase == ActionPhase::Failed);  // бинтов нет
}

TEST_CASE("перевязывать нечего: не удалось, бинт цел. Прервали: бинт цел") {
    Yard y;
    y.run({ActionKind::BandageSelf, {}, {}});
    CHECK(y.progress.phase == ActionPhase::Failed);
    y.state.wounds = {cut()};
    y.order({ActionKind::BandageSelf, {}, {}});
    y.wait_for(20);
    y.order({ActionKind::Wait, {}, {}});
    y.wait_for(60);
    CHECK(y.body.loadout.bandages == 2);
    CHECK(y.events.empty());
}

TEST_CASE("велено лечь с бинтом: ложится и бинтует дальше, сделанное не пропадает") {
    const auto time = [](float lies_down_at) {
        Yard y;
        y.state.wounds = {cut()};
        y.order({ActionKind::BandageSelf, {}, Stance::Standing});
        y.wait_for(lies_down_at);
        const float rest = y.run({ActionKind::BandageSelf, {}, Stance::Prone});
        CHECK(y.body.pose.stance == Stance::Prone);
        CHECK(y.progress.phase == ActionPhase::Done);
        CHECK(y.body.loadout.bandages == 1);
        return lies_down_at + rest;
    };
    CHECK(time(20.0f) == doctest::Approx(time(5.0f)).epsilon(0.01));
}

TEST_CASE("лежащий ради перевязки не поднимается") {
    Yard y;
    y.state.wounds = {cut()};
    y.body.pose.stance = Stance::Prone;
    y.run({ActionKind::BandageSelf, {}, Stance::Standing});
    CHECK(y.body.pose.stance == Stance::Prone);
}

TEST_CASE("выглядывает: поднимается, смотрит и возвращается в прежнюю позу") {
    for (const Stance before : {Stance::Standing, Stance::Crouching, Stance::Prone}) {
        InTrench y;
        y.body.pose.stance = before;
        y.body.pose.facing_rad = -kNorth;  // спиной: поворот идёт вместе с подъёмом
        float up = 0;
        const float took = y.run({ActionKind::Peek, kFar, {}}, 60, [&] { up += y.body.pose.exposed ? 0.05f : 0.0f; });
        CHECK(y.progress.phase == ActionPhase::Done);
        CHECK(y.body.pose.stance == before);
        CHECK_FALSE(y.body.pose.exposed);
        CHECK(std::sin(y.body.pose.facing_rad) > 0.99f);
        CHECK(up >= 3.0f);
        CHECK(up < 5.0f);
        CHECK(took > up);
    }
}

TEST_CASE("выглянуть удаётся и туда, где самого места не видно") {
    MapDesc map = trench_map();
    map.obstacles.push_back({{40, 60, 0}, {60, 61, 5}, Material::Brick});
    Yard y(map);
    y.body.pose.position = kPost;
    bool up = false;
    y.run({ActionKind::Peek, kFar, {}}, 60, [&] { up = up || y.body.pose.exposed; });
    CHECK(up);
    CHECK(y.progress.phase == ActionPhase::Done);
}

TEST_CASE("выглядывание прервали: прячется") {
    InTrench y;
    y.order({ActionKind::Peek, kFar, {}});
    y.wait_for(1);
    REQUIRE(y.body.pose.exposed);
    y.order({ActionKind::Wait, {}, {}});
    y.wait_for(0.5f);
    CHECK_FALSE(y.body.pose.exposed);
}

TEST_CASE("граната: бросает в цель, гранат меньше, сам сразу прячется") {
    InTrench y;
    const Vec3 target{50, 41, 0};
    Tick thrown = 0;
    y.run({ActionKind::ThrowGrenade, target, {}}, 60, [&] { if (!thrown && !y.launches.empty()) thrown = y.clock.tick; });
    CHECK(y.progress.phase == ActionPhase::Done);
    CHECK(y.body.loadout.grenades == 1);
    REQUIRE(y.launches.size() == 1);
    CHECK(y.launches[0].second.weapon == weapon("РГД-5"));
    CHECK(y.launches[0].second.aim_point == target);
    CHECK(y.launches[0].second.aim_error_rad > 0);
    CHECK(static_cast<float>(thrown) * 0.05f > 2.0f);
    CHECK(y.body.pose.stance == Stance::Crouching);
    CHECK_FALSE(y.body.pose.exposed);
    CHECK(y.seconds_since(thrown) < 3.2f);  // раньше, чем взорвётся

    Yard field;
    field.run({ActionKind::ThrowGrenade, target, {}});
    CHECK(field.body.pose.stance == Stance::Prone);  // в поле пригнуться мало
}

TEST_CASE("видно, где граната: сначала достаёт, потом держит без чеки, потом она летит") {
    InTrench y;
    y.body.pose.exposed = false;
    y.body.pose.stance = Stance::Crouching;
    std::vector<GrenadeIn> seen;
    float hand_s = 0.0f;
    y.run({ActionKind::ThrowGrenade, {50, 41, 0}, {}}, 60, [&] {
        const GrenadeIn now = y.progress.grenade;
        if (seen.empty() || seen.back() != now) seen.push_back(now);
        if (now == GrenadeIn::Hand && hand_s == 0.0f) hand_s = y.progress.elapsed_s;
        CHECK((now == GrenadeIn::Air) == !y.launches.empty());
    });
    CHECK(seen == std::vector{GrenadeIn::Pouch, GrenadeIn::Hand, GrenadeIn::Air});
    CHECK(hand_s > 0.5f);
}

TEST_CASE("прервали до броска: граната осталась у бойца") {
    InTrench y;
    y.order({ActionKind::ThrowGrenade, {50, 41, 0}, {}});
    y.wait_for(1.5f);
    y.order({ActionKind::Wait, {}, {}});
    y.wait_for(10);
    CHECK(y.launches.empty());
    CHECK(y.body.loadout.grenades == 2);
}

TEST_CASE("гранаты кончаются, дальше броска не кидает, сквозь крышу тоже") {
    InTrench y;
    for (int i = 0; i < 3; ++i) y.run({ActionKind::ThrowGrenade, {50, 41, 0}, {}});
    CHECK(y.launches.size() == 2);
    CHECK(y.body.loadout.grenades == 0);
    CHECK(y.progress.phase == ActionPhase::Failed);

    Yard far;
    far.run({ActionKind::ThrowGrenade, {50, 90, 0}, {}});
    CHECK(far.progress.phase == ActionPhase::Failed);
    CHECK(far.body.loadout.grenades == 2);

    MapDesc roofed = trench_map();
    roofed.obstacles.push_back({{45, 19, 0.8f}, {55, 24, 1.2f}, Material::Wood});
    Yard under(roofed);
    under.body.pose.position = kPost;
    under.run({ActionKind::ThrowGrenade, {50, 41, 0}, {}});
    CHECK(under.progress.phase == ActionPhase::Failed);
    CHECK(under.body.loadout.grenades == 2);
}

TEST_CASE("лёжа гранату не бросает: сначала встаёт на колено") {
    Yard y;
    y.body.pose.stance = Stance::Prone;
    y.run({ActionKind::ThrowGrenade, {50, 41, 0}, {}});
    REQUIRE(y.launches.size() == 1);
    CHECK(y.launches[0].second.muzzle.z > 1.0f);
    CHECK(y.launches[0].second.muzzle.z < 1.5f);
}
