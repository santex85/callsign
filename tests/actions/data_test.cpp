#include "yard.hpp"

using namespace yard;

TEST_CASE("с пустым каталогом часть создаётся, боец умеет только ждать") {
    const auto terrain = make_terrain(make_flat_map(25, 25));
    const Guide guide;
    const auto actions = make_actions(*terrain, guide, {}, {});
    Body self;
    ActionProgress p{{ActionKind::Wait, {}, {}}, ActionPhase::Running, 0, {}, 0};
    CHECK(actions->advance({{1, 20}, {1, 1}, self, {}, {}, p}).progress.phase == ActionPhase::Running);
    p.action.kind = ActionKind::MoveTo;
    CHECK(actions->advance({{1, 20}, {1, 1}, self, {}, {}, p}).progress.phase == ActionPhase::Failed);
}

TEST_CASE("без числа часть не создаётся и называет его") {
    const auto terrain = make_terrain(make_flat_map(25, 25));
    const Guide guide;
    CHECK_THROWS_AS(make_actions(*terrain, guide, catalog(), {}), std::out_of_range);

    Catalog broken;
    broken.weapons.push_back({"Ружьё", WeaponKind::SmallArm, {}});
    CHECK_THROWS_WITH_AS(make_actions(*terrain, guide, broken, numbers()), "Ружьё: нет параметра magazine_rounds", std::out_of_range);

    ParameterTable stuck = numbers();
    stuck.set("run_mps", {});
    CHECK_THROWS_AS(make_actions(*terrain, guide, catalog(), stuck), std::invalid_argument);
}

TEST_CASE("без оружия, гранат или с чужим номером оружия: не удалось, а не падение") {
    for (const ActionKind kind : {ActionKind::Shoot, ActionKind::Reload, ActionKind::ThrowGrenade}) {
        Yard y;
        y.body.loadout = {};
        y.run({kind, {50, 40, 0}, {}});
        CHECK(y.progress.phase == ActionPhase::Failed);
        y.body.loadout = {weapon("РГД-5"), 30, 30, weapon("АК-74"), 2, 2};
        y.run({kind, {50, 40, 0}, {}});
        CHECK(y.progress.phase == ActionPhase::Failed);
    }
}

TEST_CASE("цель под ногами никого не ломает") {
    for (const ActionKind kind : {ActionKind::MoveTo, ActionKind::Peek, ActionKind::Shoot, ActionKind::ThrowGrenade}) {
        Yard y;
        y.run({kind, y.body.pose.position, Stance::Standing});
        CHECK(y.progress.phase != ActionPhase::Running);
        CHECK(is_finite(y.body.pose.position));
        for (const auto& [tick, launch] : y.launches) CHECK(length(launch.aim_point - launch.muzzle) > 0.0f);
    }
}
