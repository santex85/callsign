// Дальний путь ищется кусками, и поиск могут отложить.
#include "yard.hpp"

using namespace yard;

namespace {

// Ведёт прямо, но не дальше 30 м за раз.
struct Stretches final : Navigation {
    mutable int asked = 0;
    std::optional<std::vector<Vec3>> find_path(const PathQuery& query) const override { return std::vector{query.to}; }
    std::optional<std::vector<Vec3>> find_path_start(const PathQuery& query) const override {
        ++asked;
        const Vec3 way = query.to - query.from;
        const float distance = std::hypot(way.x, way.y);
        return std::vector{distance <= 36.0f ? query.to : query.from + way * (30.0f / distance)};
    }
    std::vector<CoverSpot> find_cover(const CoverQuery&) const override { return {}; }
};

struct Runner {
    Stretches guide;
    std::unique_ptr<Terrain> terrain = make_terrain(make_flat_map(200, 200));
    std::unique_ptr<Actions> actions = make_actions(*terrain, guide, catalog(), numbers());
    Clock clock;
    Body body;
    Character character;
    FighterState state;
    ActionProgress progress;

    explicit Runner(Vec3 to, float facing_rad = kNorth, Stance stance = Stance::Standing) {
        body.id = {0};
        body.loadout = {weapon("АК-74"), 30, 120, weapon("РГД-5"), 2, 2};
        body.pose = {{50, 20, 0}, facing_rad, stance, false};
        progress = {{ActionKind::MoveTo, to, Stance::Standing}, ActionPhase::Running, 0.0f, {}, 0};
    }
    ActionInput input(bool may_find_path = true) const {
        return {clock, RandomSource(1, clock.tick).stream(RandomUse::Actions, body.id), body, character, state, progress, nullptr, may_find_path};
    }
    // Сколько метров прошёл.
    float step(bool may_find_path = true) {
        ++clock.tick;
        ActionResult result = actions->advance(input(may_find_path));
        const float moved = length(result.pose.position - body.pose.position);
        body.pose = result.pose;
        progress = std::move(result.progress);
        return moved;
    }
};

}  // namespace

TEST_CASE("дальний путь: на стыках кусков боец не останавливается и доходит до самой цели") {
    Runner r({50, 180, 0});
    const float full = r.step();
    CHECK(full > 0.1f);
    while (r.progress.phase == ActionPhase::Running && r.clock.tick < 2000) {
        const float moved = r.step();
        if (r.progress.phase == ActionPhase::Running) CHECK(moved == doctest::Approx(full).epsilon(0.01));
    }
    CHECK(r.progress.phase == ActionPhase::Done);
    CHECK(r.body.pose.position == Vec3{50, 180, 0});
    CHECK(r.guide.asked > 3);
    CHECK(r.guide.asked < 12);
}

TEST_CASE("поиск пути отложили: боец встаёт и поворачивается, а с разрешением бежит") {
    Runner r({50, 180, 0}, -kNorth, Stance::Prone);
    CHECK(r.actions->path_need(r.input()) == PathNeed::Now);
    for (int i = 0; i < 100; ++i) CHECK(r.step(false) == 0.0f);
    CHECK(r.guide.asked == 0);
    CHECK(r.progress.phase == ActionPhase::Running);
    CHECK(r.body.pose.stance == Stance::Standing);
    CHECK(r.body.pose.facing_rad == doctest::Approx(kNorth));
    CHECK(r.step() > 0.1f);
}

TEST_CASE("продолжение пути отложили: боец добегает до конца куска и ждёт там") {
    Runner r({50, 180, 0});
    r.step();
    CHECK(r.actions->path_need(r.input()) == PathNeed::None);
    bool soon = false;
    for (int i = 0; i < 400; ++i) {
        soon = soon || r.actions->path_need(r.input()) == PathNeed::Soon;
        r.step(false);
    }
    CHECK(soon);
    CHECK(r.guide.asked == 1);
    CHECK(r.progress.phase == ActionPhase::Running);
    CHECK(r.body.pose.position.y == doctest::Approx(50.0f));
    CHECK(r.actions->path_need(r.input()) == PathNeed::Now);
    CHECK(r.step() > 0.1f);
}

TEST_CASE("путь не нужен тому, кто не идёт, и тому, кто уже знает дорогу до цели") {
    Runner r({50, 40, 0});
    CHECK(r.actions->path_need(r.input()) == PathNeed::Now);
    r.step();
    CHECK(r.actions->path_need(r.input()) == PathNeed::None);
    r.progress = {{ActionKind::Wait, {}, Stance::Standing}, ActionPhase::Running, 0.0f, {}, 0};
    CHECK(r.actions->path_need(r.input()) == PathNeed::None);
}
