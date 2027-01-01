// Тела не занимают одно место: обход, теснота, раненые, занятая цель.
#include <numbers>

#include "yard.hpp"

using namespace yard;

namespace {

// Человек сверху: отрезок вдоль тела и полуширина. Считается заново, не кодом действий.
float gap(const Pose& a, const Pose& b) {
    const auto points = [](const Pose& pose) {
        const BodyShape& shape = catalog().body.at(pose);
        const float half = std::max(shape.half_length_m - shape.half_width_m, 0.0f);
        std::vector<Vec2> line;
        for (int i = -20; i <= 20; ++i) {
            const float at = half * static_cast<float>(i) / 20.0f;
            line.push_back({pose.position.x + std::cos(pose.facing_rad) * at, pose.position.y + std::sin(pose.facing_rad) * at});
        }
        return line;
    };
    float least = 1000.0f;
    for (const Vec2 p : points(a)) {
        for (const Vec2 q : points(b)) least = std::min(least, std::hypot(p.x - q.x, p.y - q.y));
    }
    return least - catalog().body.at(a).half_width_m - catalog().body.at(b).half_width_m;
}

// Несколько человек на одной земле. Все действуют разом, глядя на прошлый шаг.
struct Group {
    struct Man {
        Body body;
        ActionProgress progress;
        FighterState state;
    };

    explicit Group(const MapDesc& map = make_flat_map(100.0f, 100.0f))
        : terrain(make_terrain(map)), actions(make_actions(*terrain, guide, catalog(), numbers())) {}
    Group(const Group&) = delete;

    std::size_t add(Vec3 at, float facing_rad, Stance stance, Action action = {}, Condition condition = Condition::Active) {
        Man man;
        man.body.id = {static_cast<std::uint32_t>(men.size())};
        man.body.pose = {at, facing_rad, stance, false};
        man.body.loadout = {weapon("АК-74"), 30, 120, weapon("РГД-5"), 2, 2};
        man.body.condition = condition;
        man.progress = {action, ActionPhase::Running, 0.0f, {}, 0};
        men.push_back(man);
        return men.size() - 1;
    }
    void step() {
        ++clock.tick;
        const std::vector<Man> before = men;
        for (std::size_t i = 0; i < men.size(); ++i) {
            if (before[i].body.condition != Condition::Active) continue;
            std::vector<Neighbour> near;
            for (const Man& other : before) {
                const Vec3 apart = other.body.pose.position - before[i].body.pose.position;
                if (other.body.id == before[i].body.id || std::hypot(apart.x, apart.y) > neighbour_reach_m) continue;
                near.push_back({other.body.id, other.body.pose, other.body.condition});
            }
            ActionResult result =
                actions->advance({clock, RandomSource(1, clock.tick).stream(RandomUse::Actions, before[i].body.id), before[i].body, Character{},
                                  before[i].state, before[i].progress, nullptr, true, near});
            men[i].body.pose = result.pose;
            men[i].progress = std::move(result.progress);
        }
    }
    // Самый тесный просвет за всё время. Меньше нуля: тела перекрывались.
    float run(float seconds) {
        float tightest = 1000.0f;
        for (int i = 0; i < std::lround(seconds * 20.0f); ++i) {
            step();
            tightest = std::min(tightest, closest());
        }
        return tightest;
    }
    float closest() const {
        float least = 1000.0f;
        for (std::size_t i = 0; i < men.size(); ++i) {
            for (std::size_t j = i + 1; j < men.size(); ++j) least = std::min(least, gap(men[i].body.pose, men[j].body.pose));
        }
        return least;
    }
    bool done(std::size_t i) const { return men[i].progress.phase == ActionPhase::Done; }

    Guide guide;
    std::unique_ptr<Terrain> terrain;
    std::unique_ptr<Actions> actions;
    Clock clock;
    std::vector<Man> men;
};

constexpr float touch = -0.02f;  // запас на округление и на то, что отрезок здесь разбит на точки
constexpr float kSouth = -kNorth;
constexpr float kEast = 0.0f, kWest = std::numbers::pi_v<float>;

Action go(Vec3 to, Stance stance = Stance::Standing) { return {ActionKind::MoveTo, to, stance}; }

}  // namespace

TEST_CASE("встречные расходятся: не касаются, оба доходят и почти не теряют времени") {
    for (const Stance stance : {Stance::Standing, Stance::Crouching, Stance::Prone}) {
        for (const float aside : {0.0f, 0.1f, -0.3f}) {
            CAPTURE(static_cast<int>(stance));
            CAPTURE(aside);
            const auto alone = [&] {
                Group g;
                g.add({50, 20, 0}, kNorth, stance, go({50, 30, 0}, stance));
                while (!g.done(0) && g.clock.tick < 2000) g.step();
                return g.clock.tick;
            }();
            Group g;
            g.add({50, 20, 0}, kNorth, stance, go({50, 30, 0}, stance));
            g.add({50 + aside, 30, 0}, kSouth, stance, go({50 + aside, 20, 0}, stance));
            float tightest = 1000.0f;
            while (!(g.done(0) && g.done(1)) && g.clock.tick < 2000) tightest = std::min(tightest, g.run(0.05f));
            CHECK(g.done(0));
            CHECK(g.done(1));
            CHECK(tightest >= touch);
            CHECK(static_cast<float>(g.clock.tick) < 1.3f * static_cast<float>(alone) + 20.0f);
        }
    }
}

TEST_CASE("стороны равны: встречные проходят зеркально, и порядок в списке ничего не меняет") {
    Group g, swapped;
    const Action north = go({50, 30, 0}), south = go({50, 20, 0});
    g.add({50, 20, 0}, kNorth, Stance::Standing, north);
    g.add({50, 30, 0}, kSouth, Stance::Standing, south);
    swapped.add({50, 30, 0}, kSouth, Stance::Standing, south);
    swapped.add({50, 20, 0}, kNorth, Stance::Standing, north);
    for (int i = 0; i < 100; ++i) {
        g.step(), swapped.step();
        const Vec3 a = g.men[0].body.pose.position, b = g.men[1].body.pose.position;
        CHECK(a.x + b.x == doctest::Approx(100.0f).epsilon(0.0005));
        CHECK(a.y + b.y == doctest::Approx(50.0f).epsilon(0.0005));
        CHECK(a == swapped.men[1].body.pose.position);
        CHECK(b == swapped.men[0].body.pose.position);
    }
}

TEST_CASE("лоб в лоб оба берут вправо: иначе танцевали бы друг перед другом") {
    Group g;
    g.add({50, 20, 0}, kNorth, Stance::Standing, go({50, 30, 0}));
    g.add({50, 30, 0}, kSouth, Stance::Standing, go({50, 20, 0}));
    float right = 50.0f;
    for (int i = 0; i < 60; ++i) g.step(), right = std::max(right, g.men[0].body.pose.position.x);
    CHECK(right > 50.15f);
}

TEST_CASE("стоящего на пути обходят с той стороны, где он меньше мешает") {
    for (const float aside : {-0.2f, 0.2f}) {
        Group g;
        g.add({50, 20, 0}, kNorth, Stance::Standing, go({50, 30, 0}));
        g.add({50 + aside, 25, 0}, kNorth, Stance::Standing);
        g.men[1].progress.action = {ActionKind::Peek, {50, 60, 0}, Stance::Standing};
        float left = 50.0f, right = 50.0f;
        while (!g.done(0) && g.clock.tick < 200) {
            g.step();
            left = std::min(left, g.men[0].body.pose.position.x);
            right = std::max(right, g.men[0].body.pose.position.x);
        }
        CHECK(g.done(0));
        CHECK((aside > 0.0f ? 50.0f - left : right - 50.0f) > 0.2f);
        CHECK((aside > 0.0f ? right - 50.0f : 50.0f - left) < 0.05f);
    }
}

TEST_CASE("в косом окопе с зубчатой стенкой, обходя человека, на стенку не лезут") {
    MapDesc map = make_flat_map(100.0f, 100.0f);
    for (float along = 40.0f; along < 60.0f; along += 0.25f) set_height(map, along - 0.5f, along - 0.5f, along + 0.5f, along + 0.5f, -1.1f);
    for (const float shift : {-0.3f, -0.15f, 0.0f, 0.15f, 0.3f}) {
        for (const Stance stance : {Stance::Crouching, Stance::Prone}) {
            CAPTURE(shift);
            CAPTURE(static_cast<int>(stance));
            Group g(map);
            g.add({47, 47, -1.1f}, kNorth / 2, stance, go({53, 53, -1.1f}, stance));
            g.add({50 + shift, 50 - shift, -1.1f}, kNorth / 2, Stance::Crouching);
            float highest = -2.0f;
            while (!g.done(0) && g.clock.tick < 1200) g.step(), highest = std::max(highest, g.men[0].body.pose.position.z);
            CHECK(g.done(0));
            CHECK(highest < -1.0f);
        }
    }
}

TEST_CASE("всех послали в одну точку: никто ни на ком не стоит, и все считают, что пришли") {
    Group g;
    for (int i = 0; i < 6; ++i) {
        const float angle = static_cast<float>(i) * 1.0472f;
        g.add({50 + 6 * std::cos(angle), 30 + 6 * std::sin(angle), 0}, angle, Stance::Standing, go({50, 30, 0}));
    }
    CHECK(g.run(15.0f) >= touch);
    for (std::size_t i = 0; i < g.men.size(); ++i) {
        CHECK(g.done(i));
        CHECK(std::hypot(g.men[i].body.pose.position.x - 50, g.men[i].body.pose.position.y - 30) < 2.0f);
        g.men[i].progress = {{}, ActionPhase::Running, 0.0f, {}, 0};  // дальше просто стоят
    }
    g.run(3.0f);
    CHECK(g.closest() >= touch);
}

TEST_CASE("узкий окоп: встречные не застревают ни в рост, ни ползком, и из окопа не вылезают") {
    for (const Stance stance : {Stance::Crouching, Stance::Prone}) {
        CAPTURE(static_cast<int>(stance));
        Group g(trench_map());
        g.add({45, 20.5f, -1.1f}, kEast, stance, go({55, 20.5f, -1.1f}, stance));
        g.add({55, 20.5f, -1.1f}, kWest, stance, go({45, 20.5f, -1.1f}, stance));
        float highest = -2.0f;
        while (!(g.done(0) && g.done(1)) && g.clock.tick < 1600) {
            g.step();
            for (const auto& man : g.men) highest = std::max(highest, man.body.pose.position.z);
        }
        CHECK(g.done(0));
        CHECK(g.done(1));
        CHECK(highest < -1.0f);
        CHECK(g.closest() > 0.0f);
    }
}

TEST_CASE("лежащий поперёк узкого окопа не запирает его") {
    Group g(trench_map());
    g.add({45, 20.5f, -1.1f}, kEast, Stance::Crouching, go({55, 20.5f, -1.1f}, Stance::Crouching));
    g.add({50, 20.5f, -1.1f}, kNorth, Stance::Prone);
    while (!g.done(0) && g.clock.tick < 600) g.step();
    CHECK(g.done(0));
    CHECK(g.men[0].body.pose.position.x == doctest::Approx(55.0f));
    CHECK(g.clock.tick < 215);  // протиснулся и дальше идёт с прежней скоростью
}

TEST_CASE("ложатся рядом или оказались на одном месте: расползаются и больше не касаются") {
    const Action lie{ActionKind::ChangeStance, {}, Stance::Prone};
    for (const float apart : {0.0f, 0.3f, 0.6f}) {
        CAPTURE(apart);
        Group g;
        g.add({50, 20, 0}, kNorth, Stance::Standing, lie);
        g.add({50 + apart, 20, 0}, kEast, Stance::Standing, lie);
        g.run(2.0f);
        for (auto& man : g.men) man.progress = {{}, ActionPhase::Running, 0.0f, {}, 0};
        g.run(4.0f);
        CHECK(g.men[0].body.pose.stance == Stance::Prone);
        CHECK(g.men[1].body.pose.stance == Stance::Prone);
        CHECK(g.closest() >= touch);
        const Vec3 there = g.men[0].body.pose.position;
        g.run(1.0f);
        CHECK(g.men[0].body.pose.position == there);  // разошлись и успокоились
    }
}

TEST_CASE("лежат крест-накрест: расползаются") {
    Group g;
    g.add({50, 20, 0}, kNorth, Stance::Prone);
    g.add({50.1f, 20.1f, 0}, kEast, Stance::Prone);
    g.run(6.0f);
    CHECK(g.closest() >= touch);
}

TEST_CASE("ложась, место освобождает заранее") {
    Group g;
    g.add({50, 20, 0}, kNorth, Stance::Standing, {ActionKind::ChangeStance, {}, Stance::Prone});
    g.add({50.6f, 20, 0}, kEast, Stance::Standing, {ActionKind::ChangeStance, {}, Stance::Prone});
    while (g.men[0].body.pose.stance != Stance::Prone) g.step();
    CHECK(g.closest() >= touch);
}

TEST_CASE("ложась с бинтом, место тоже освобождает заранее") {
    Group g;
    for (const float x : {50.0f, 50.6f}) {
        const std::size_t i = g.add({x, 20, 0}, x == 50.0f ? kNorth : kEast, Stance::Standing, {ActionKind::BandageSelf, {}, Stance::Prone});
        g.men[i].state.wounds = {{BodyRegion::Arm, 0.1f, 0.5f}};
    }
    while (g.men[0].body.pose.stance != Stance::Prone && g.clock.tick < 200) g.step();
    CHECK(g.men[0].body.pose.stance == Stance::Prone);
    CHECK(g.closest() >= touch);
}

TEST_CASE("лежащий разворачивается к врагу, даже если рядом сосед") {
    Group g;
    g.add({50, 20, 0}, kEast, Stance::Prone, {ActionKind::Peek, {50, 60, 0}, Stance::Prone});
    g.add({50, 20.6f, 0}, kEast, Stance::Prone);
    CHECK(g.run(5.0f) >= touch);
    CHECK(std::abs(g.men[0].body.pose.facing_rad - kNorth) < 0.1f);
    CHECK(g.closest() >= touch);
}

TEST_CASE("через убитого и раненого проходят не задерживаясь, но на нём не остаются") {
    for (const Condition condition : {Condition::Dead, Condition::Incapacitated}) {
        Group free, g;
        free.add({50, 20, 0}, kNorth, Stance::Standing, go({50, 30, 0}));
        g.add({50, 20, 0}, kNorth, Stance::Standing, go({50, 30, 0}));
        const std::size_t lying = g.add({50, 25, 0}, kEast, Stance::Prone, {}, condition);
        while (!free.done(0) && free.clock.tick < 600) free.step();
        while (!g.done(0) && g.clock.tick < 600) g.step();
        CHECK(g.clock.tick == free.clock.tick);
        CHECK(g.men[lying].body.pose.position == Vec3{50, 25, 0});

        g.men[0].progress = {go({50, 25, 0}), ActionPhase::Running, 0.0f, {}, 0};
        g.run(6.0f);
        g.men[0].progress = {{}, ActionPhase::Running, 0.0f, {}, 0};
        g.run(3.0f);
        CHECK(g.closest() >= touch);
        CHECK(g.men[lying].body.pose.position == Vec3{50, 25, 0});
    }
}

TEST_CASE("расходясь, боец не влезает на стенку и не проходит сквозь стену") {
    Group g(trench_map());
    g.add({50, 20.3f, -1.1f}, kEast, Stance::Crouching);
    g.add({50.1f, 20.3f, -1.1f}, kEast, Stance::Crouching);
    g.run(4.0f);
    CHECK(g.closest() >= touch);
    for (const auto& man : g.men) CHECK(man.body.pose.position.z == doctest::Approx(-1.1f));

    Group across(trench_map());  // друг от друга поперёк окопа некуда: расходятся вдоль
    across.add({50, 20.35f, -1.1f}, kEast, Stance::Crouching);
    across.add({50, 20.65f, -1.1f}, kEast, Stance::Crouching);
    across.run(4.0f);
    CHECK(across.closest() >= touch);
    for (const auto& man : across.men) CHECK(man.body.pose.position.z == doctest::Approx(-1.1f));

    MapDesc map = make_flat_map(100.0f, 100.0f);
    map.obstacles.push_back({{50.35f, 15, 0}, {50.6f, 25, 2}, Material::Brick});
    Group wall(map);
    wall.add({50, 20, 0}, kNorth, Stance::Standing);
    wall.add({49.9f, 20, 0}, kNorth, Stance::Standing);
    wall.run(4.0f);
    CHECK(wall.closest() >= touch);
    for (const auto& man : wall.men) CHECK(man.body.pose.position.x < 50.11f);  // плечом в стену не глубже сантиметра
}

TEST_CASE("человек над головой или внизу не мешает") {
    Group g;
    g.add({50, 20, 0}, kNorth, Stance::Standing, go({50, 30, 0}));
    g.men[0].body.pose.position.z = 0.0f;
    g.add({50, 25, 4.0f}, kNorth, Stance::Standing, {}, Condition::Active);
    g.men[1].body.pose.position.z = 4.0f;
    ActionInput in{g.clock, RandomSource(1, 1).stream(RandomUse::Actions, FighterId{0}), g.men[0].body, Character{}, FighterState{}, g.men[0].progress};
    const std::vector<Neighbour> above{{{1}, {{50, 20.3f, 4.0f}, 0.0f, Stance::Standing, false}, Condition::Active}};
    const Pose free = g.actions->advance(in).pose;
    in.neighbours = above;
    CHECK(g.actions->advance(in).pose.position == free.position);
}

TEST_CASE("обходя человека, в низкое препятствие не заходят: ни в бревно, ни в накат") {
    for (const float height : {0.3f, 0.5f, 0.8f}) {
        CAPTURE(height);
        MapDesc map = make_flat_map(100.0f, 100.0f);
        map.obstacles.push_back({{50.3f, 22, 0}, {53, 40, height}, Material::Wood});
        Group g(map);
        g.add({50, 20, 0}, kNorth, Stance::Standing, go({50, 42, 0}));
        g.add({50, 42, 0}, kSouth, Stance::Standing, go({50, 20, 0}));
        float deepest = 0.0f;
        while (!(g.done(0) && g.done(1)) && g.clock.tick < 400) {
            g.step();
            for (const auto& man : g.men) {
                const Vec3 at = man.body.pose.position;
                if (at.y > 22 && at.y < 40) deepest = std::max(deepest, at.x + 0.25f - 50.3f);
            }
        }
        CHECK(g.done(0));
        CHECK(g.done(1));
        CHECK(deepest < 0.05f);
    }
}

TEST_CASE("двое ползут в одну сторону друг на друге: расходятся на ходу") {
    for (const float blocked_s : {0.0f, 1.1f}) {  // и когда оба уже протискиваются
        CAPTURE(blocked_s);
        Group g;
        g.add({50, 20, 0}, kNorth, Stance::Prone, go({50, 32, 0}, Stance::Prone));
        g.add({50.1f, 20, 0}, kNorth, Stance::Prone, go({51.6f, 32, 0}, Stance::Prone));
        for (auto& man : g.men) man.progress.blocked_s = blocked_s;
        g.run(2.5f);
        CHECK(g.run(20.0f) >= touch);
    }
}

TEST_CASE("протискивается медленнее, чем ходит") {
    const auto walked = [](bool tight) {
        Group g(trench_map());
        g.add({45, 20.5f, -1.1f}, kEast, Stance::Crouching, go({55, 20.5f, -1.1f}, Stance::Crouching));
        if (tight) {
            g.add({45.6f, 20.5f, -1.1f}, kNorth, Stance::Crouching);
            g.men[0].progress.blocked_s = number("patience_s");
        }
        g.step();
        return length(g.men[0].body.pose.position - Vec3{45, 20.5f, -1.1f});
    };
    CHECK(walked(true) == doctest::Approx(walked(false) * number("squeeze_share")).epsilon(0.01));
}

TEST_CASE("от раненого отходят сразу целиком: сам он не подвинется") {
    Group wounded, active;
    for (Group* g : {&wounded, &active}) {
        g->add({50, 20, 0}, kNorth, Stance::Standing);
        g->add({50.46f, 20, 0}, kNorth, Stance::Standing, {}, g == &wounded ? Condition::Incapacitated : Condition::Active);
        g->step();
    }
    CHECK(wounded.closest() >= 0.0f);
    CHECK(50.0f - wounded.men[0].body.pose.position.x > 1.5f * (50.0f - active.men[0].body.pose.position.x));
}

TEST_CASE("место занято, но до него далеко: боец ещё не пришёл") {
    Group g(trench_map());
    g.add({45, 20.5f, -1.1f}, kEast, Stance::Crouching, go({50, 20.5f, -1.1f}, Stance::Crouching));
    g.add({48.3f, 20.5f, -1.1f}, kNorth, Stance::Prone);  // не пускает дальше 47,8, до цели ещё 2,2 м
    g.add({49.95f, 20.5f, -1.1f}, kNorth, Stance::Crouching);
    while (!g.done(0) && g.clock.tick < 1200) g.step();
    CHECK(g.done(0));
    CHECK(std::abs(g.men[0].body.pose.position.x - 50.0f) <= number("taken_near_m") + 0.01f);
}

TEST_CASE("обходит с той стороны, откуда до точки пути прямая дорога") {
    MapDesc map = make_flat_map(100.0f, 100.0f);
    map.obstacles.push_back({{50.3f, 27, 0}, {56, 28, 2}, Material::Brick});
    Group g(map);
    g.add({50, 20, 0}, kNorth, Stance::Standing, go({50, 32, 0}));
    g.add({50, 26.4f, 0}, kNorth, Stance::Standing);
    while (g.men[0].progress.phase == ActionPhase::Running && g.clock.tick < 400) g.step();
    CHECK(g.done(0));
}
