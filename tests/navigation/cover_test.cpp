#include <limits>
#include <numbers>
#include <thread>

#include "callsign/contracts/random.hpp"
#include "field.hpp"

using namespace field;

namespace {

constexpr float muzzle = 1.68f;
constexpr Vec2 ditch_low{75, 20}, ditch_high{77, 40};

bool in_ditch(const CoverSpot& spot) {
    return spot.position.x > ditch_low.x && spot.position.x < ditch_high.x && spot.position.y > ditch_low.y && spot.position.y < ditch_high.y;
}

std::vector<FamiliarArea> along_ditch() {
    std::vector<FamiliarArea> areas;
    for (float y = 20.5f; y < 40.0f; y += 1.0f) areas.push_back({{76, y, -1}, 1.2f});
    return areas;
}

bool same(const std::vector<CoverSpot>& a, const std::vector<CoverSpot>& b) {
    return std::equal(a.begin(), a.end(), b.begin(), b.end(), [](const CoverSpot& x, const CoverSpot& y) {
        return x.position == y.position && x.stance == y.stance && x.gives == y.gives && x.path_length_m == y.path_length_m &&
               x.is_current == y.is_current && x.can_return_fire == y.can_return_fire;
    });
}

}  // namespace

TEST_CASE("укрытия нет: ответ пустой") {
    Field f = flat();
    SUBCASE("ровное поле") {
        f.build();
        CHECK(Ask{f, f.at(50, 50), {shooter({50, 90, 0})}}.covers().empty());
        CHECK(Ask{f, f.at(50, 50), {mortar()}, {{{50, 50, 0}, 50}}}.covers().empty());
    }
    SUBCASE("кусты пулю не держат") {
        f.put({48, 54, 0}, {52, 55, 2}, Material::Foliage);
        f.build();
        CHECK(Ask{f, f.at(50, 50), {shooter({50, 90, 0})}}.covers().empty());
    }
    SUBCASE("спросили ни о чём") {
        f.dig({45, 48}, {55, 49}, -1.1f);
        f.build();
        const Vec3 from = f.at(50, 50);
        CHECK(Ask{f, from, {}}.covers().empty());
        Threat tripwire;
        tripwire.saved_by = {Protection::GoAround, Protection::StandStill};
        CHECK(Ask{f, from, {tripwire}}.covers().empty());
        CHECK(Ask{f, from, {mortar()}, {}, 30.0f, 0}.covers().empty());
        CHECK(Ask{f, {-5, 50, 0}, {mortar()}}.covers().empty());
        CHECK(Ask{f, from, {mortar()}, {}, std::numeric_limits<float>::quiet_NaN()}.covers().empty());
        CHECK_FALSE(Ask{f, from, {mortar()}}.covers().empty());
        CHECK_FALSE(Ask{f, from, {mortar()}, {}, std::numeric_limits<float>::infinity()}.covers().empty());
    }
}

TEST_CASE("прячется за камень с обратной от стрелка стороны") {
    Field f = flat();
    f.put({49, 55, 0}, {51, 56, 1.2f});
    f.build();
    for (const float angle : {0.0f, 0.8f, 1.6f, 2.4f, 3.2f, 4.0f, 4.8f, 5.6f}) {
        CAPTURE(angle);
        const Vec3 enemy{50 + 40 * std::cos(angle), 55.5f + 40 * std::sin(angle), 0};
        const auto covers = Ask{f, f.at(45, 50), {shooter(enemy)}, {{{50, 55.5f, 0}, 10}}}.covers();
        REQUIRE_FALSE(covers.empty());
        for (const CoverSpot& spot : covers) {
            CHECK(f.safe(spot, enemy + Vec3{0, 0, muzzle}));
            CHECK(gives(spot, Protection::Parapet));
            const float side = (spot.position.x - 50) * std::cos(angle) + (spot.position.y - 55.5f) * std::sin(angle);
            CHECK(side < 0.0f);
        }
    }
}

// Главное правило: о месте, которого боец не видел и не знает, ответ молчит.
TEST_CASE("укрытие, которого боец не видел и не знает, в ответ не попадает") {
    Field f = flat();
    f.dig(ditch_low, ditch_high, -1.0f);
    const auto ask = [&](std::vector<FamiliarArea> familiar) {
        return Ask{f, f.at(60, 30), {shooter({40, 95, 0})}, std::move(familiar)}.covers();
    };
    SUBCASE("канава за листвой") {
        f.put({70, 10, 0}, {71, 50, 2}, Material::Foliage);
        f.build();
        CHECK(ask({}).empty());
        CHECK(ask({{{60, 30, 0}, 5}}).empty());  // знает другое место
        const auto known = ask(along_ditch());
        REQUIRE_FALSE(known.empty());
        for (const CoverSpot& spot : known) CHECK(in_ditch(spot));
    }
    SUBCASE("за сплошной стеной") {
        f.put({70, 10, 0}, {70.3f, 50, 2}, Material::Brick);
        f.build();
        for (const CoverSpot& spot : ask({})) CHECK(f.could_know(spot.position, {60, 30, 1.5f}, {}));  // видит землю за концом стены
        bool found = false;
        for (const CoverSpot& spot : Ask{f, f.at(60, 30), {shooter({40, 95, 0})}, along_ditch(), 60.0f}.covers()) found = found || in_ditch(spot);
        CHECK(found);
    }
    SUBCASE("без листвы виден край, и канава находится") {
        f.build();
        const auto covers = ask({});
        REQUIRE_FALSE(covers.empty());
        for (const CoverSpot& spot : covers) CHECK(in_ditch(spot));
    }
    SUBCASE("знает только часть канавы") {
        f.put({70, 10, 0}, {71, 50, 2}, Material::Foliage);
        f.build();
        const auto covers = ask({{{76, 25, -1}, 1.5f}});
        REQUIRE_FALSE(covers.empty());
        for (const CoverSpot& spot : covers) CHECK(std::hypot(spot.position.x - 76, spot.position.y - 25) <= 1.5f);
    }
}

TEST_CASE("преграда, которой боец не видит, в счёт не идёт, даже если само место видно") {
    Field f = flat();
    const Vec3 enemy{50, 90, 0};
    const auto ask = [&](std::vector<FamiliarArea> familiar) { return Ask{f, f.at(50, 40), {shooter(enemy)}, std::move(familiar)}.covers(); };
    f.put({40, 50, 0}, {60, 50.5f, 2}, Material::Foliage);
    SUBCASE("стенка вплотную за листвой: ответ такой же, как без неё") {
        f.put({40, 50.6f, 0}, {60, 50.9f, 1.2f});
        f.build();
        CHECK(ask({}).empty());
        const auto known = ask({{{50, 50, 0}, 3}});
        REQUIRE_FALSE(known.empty());
        for (const CoverSpot& spot : known) CHECK(f.safe(spot, enemy + Vec3{0, 0, muzzle}));
        CHECK_FALSE(ask({{{50, 51, 0}, 1}}).empty());  // знакома сама стенка, места перед ней видны
    }
    SUBCASE("стенка выше листвы: верх виден") {
        f.put({40, 50.6f, 0}, {60, 50.9f, 3});
        f.build();
        CHECK_FALSE(ask({}).empty());
    }
    SUBCASE("стоит у самой листвы: про стенку за ней не знает и тут") {
        f.put({40, 50.6f, 0}, {60, 50.9f, 2});
        f.build();
        CHECK(Ask{f, f.at(50, 49.6f), {shooter(enemy)}}.covers().empty());
        const auto known = Ask{f, f.at(50, 49.6f), {shooter(enemy)}, {{{50, 50, 0}, 3}}}.covers();
        REQUIRE_FALSE(known.empty());
        CHECK(known.front().is_current);
    }
    SUBCASE("ствол внутри листвы: листву видно, а ствола нет") {
        for (const bool trunk : {true, false}) {
            CAPTURE(trunk);
            Field tree = flat();
            tree.put({48, 50, 0}, {52, 53, 2.5f}, Material::Foliage);
            if (trunk) tree.put({49, 51, 0}, {51, 51.5f, 2}, Material::Wood);
            tree.build();
            CHECK(Ask{tree, tree.at(50, 40), {shooter(enemy)}}.covers().empty());
            CHECK(Ask{tree, tree.at(50, 49.5f), {shooter(enemy)}}.covers().empty());
            CHECK(Ask{tree, tree.at(50, 40), {shooter(enemy)}, {{{50, 51, 0}, 3}}}.covers().empty() != trunk);
        }
    }
    SUBCASE("насыпь за листвой") {
        f.dig({40, 50.5f}, {60, 51.5f}, 1);
        f.build();
        CHECK(ask({}).empty());
        CHECK_FALSE(ask({{{50, 50, 0}, 3}}).empty());
    }
    SUBCASE("невидимая стенка не прячет от него видимую") {
        f.put({40, 50.6f, 0}, {60, 50.9f, 1.2f});
        f.put({40, 51, 0}, {60, 51.3f, 3});
        f.build();
        CHECK_FALSE(ask({}).empty());
    }
}

TEST_CASE("перекрытие за листвой: от мин не обещает, пока боец о нём не знает") {
    Field f = flat();
    f.put({48, 50, 1.9f}, {52, 52, 2.1f}, Material::Wood);
    f.put({40, 49, 0.6f}, {60, 49.5f, 3}, Material::Foliage);  // землю под ней видно
    f.build();
    const auto ask = [&](std::vector<FamiliarArea> familiar) { return Ask{f, f.at(50, 40), {mortar()}, std::move(familiar)}.covers(); };
    CHECK(f.could_know(f.at(50, 51), f.at(50, 40) + Vec3{0, 0, 1.6f}, {}));
    CHECK(ask({}).empty());
    CHECK_FALSE(ask({{{50, 51, 0}, 2}}).empty());
}

TEST_CASE("от взгляда прячет и листва: стоя за кустом лучше, чем лёжа рядом") {
    Field f = flat();
    f.put({46, 50, 0}, {52, 50.3f, 0.5f});
    f.put({48, 50.4f, 0}, {49, 51, 2.5f}, Material::Foliage);  // только за частью преграды
    f.build();
    Threat watcher = shooter({50, 90, 0});
    watcher.saved_by = {Protection::Concealment};
    const auto covers = Ask{f, f.at(47.5f, 44), {watcher}}.covers();
    bool low = false, standing = false;
    for (const CoverSpot& spot : covers) {
        CHECK(gives(spot, Protection::Concealment));
        CHECK_FALSE((spot.stance == Stance::Standing && gives(spot, Protection::Parapet)));
        low = low || spot.stance == Stance::Prone;
        standing = standing || (spot.stance == Stance::Standing && spot.position.x > 48 && spot.position.x < 49);
    }
    CHECK(low);
    CHECK(standing);
}

TEST_CASE("за глухой стеной укрытие не угадывает, даже если оно там есть") {
    Field f = flat();
    f.put({40, 55, 0}, {60, 55.3f, 2.5f});
    f.build();
    // Враг с этой же стороны стены: спрятаться можно только за ней.
    const Ask ask{f, f.at(50, 50), {shooter({50, 20, 0})}, {}, 40.0f};
    CHECK(ask.covers().empty());
    Ask knows = ask;
    knows.familiar = {{{50, 57, 0}, 2}};
    const auto covers = knows.covers();
    REQUIRE_FALSE(covers.empty());
    for (const CoverSpot& spot : covers) {
        CHECK(spot.position.y > 55.3f);
        CHECK(spot.path_length_m > 2 * std::hypot(10.0f, 5.0f) * 0.9f);  // путь в обход, а не сквозь стену
    }
}

TEST_CASE("окоп в двух шагах: стоит в рост, может ответить") {
    Field f = flat();
    f.dig({30, 21}, {70, 21.5f}, 0.55f);
    f.dig({30, 20}, {70, 21}, -1.1f);
    f.dig({30, 3}, {70, 3.5f}, 0.55f);
    f.dig({30, 2}, {70, 3}, -1.1f);
    f.build();
    const Vec3 enemy{50, 82, 0};
    const auto covers = Ask{f, f.at(50, 18.5f), {shooter(enemy)}}.covers();
    REQUIRE(covers.size() == 8);
    // Бруствер впереди уже закрывает его самого, но только лёжа.
    CHECK(covers[0].is_current);
    CHECK(covers[0].stance == Stance::Prone);
    const auto trench = std::find_if(covers.begin(), covers.end(), [](const CoverSpot& spot) { return spot.position.y > 20; });
    REQUIRE(trench != covers.end());
    CHECK(trench->path_length_m < 2.5f);
    CHECK(trench->stance == Stance::Standing);
    CHECK(trench->can_return_fire);
    CHECK(trench->position.y < 21);
    for (std::size_t i = 0; i < covers.size(); ++i) {
        CHECK(covers[i].is_current == (i == 0));
        CHECK(f.safe(covers[i], enemy + Vec3{0, 0, muzzle}));
        for (std::size_t j = 1; j < i; ++j) {
            if (covers[i].stance == covers[j].stance) CHECK(length(covers[i].position - covers[j].position) >= number("spot_spacing_m"));
        }
        if (i > 0) CHECK(covers[i].path_length_m >= covers[i - 1].path_length_m);
    }
    SUBCASE("вблизи стрелок видит макушку, и стоять уже нельзя") {
        const Vec3 near{50, 35, 0};
        const auto low = Ask{f, f.at(50, 18.5f), {shooter(near)}}.covers();
        REQUIRE_FALSE(low.empty());
        for (const CoverSpot& spot : low) {
            CHECK(spot.stance != Stance::Standing);
            CHECK(f.safe(spot, near + Vec3{0, 0, muzzle}));
        }
    }
}

TEST_CASE("уже укрыт: место под ним в ответе первым, даже если просят одно") {
    Field f = flat();
    f.dig({30, 20}, {70, 21}, -1.1f);
    f.build();
    const Vec3 from = f.at(50.1f, 20.4f);
    for (const std::uint32_t count : {1u, 5u}) {
        const auto covers = Ask{f, from, {mortar()}, {}, 30.0f, count}.covers();
        REQUIRE(covers.size() == count);
        CHECK(covers[0].is_current);
        CHECK(covers[0].position == from);
        CHECK(covers[0].path_length_m == 0.0f);
        for (std::size_t i = 1; i < covers.size(); ++i) CHECK_FALSE(covers[i].is_current);
    }
    CHECK(Ask{f, f.at(50, 40), {mortar()}, {{{50, 20.5f, 0}, 3}}, 10.0f}.covers().empty());  // дальше, чем просили
}

TEST_CASE("от мин: окоп и перекрытие, но не стена") {
    Field f = flat();
    f.put({40, 55, 0}, {60, 55.3f, 2});
    f.dig({30, 20}, {70, 21}, -1.1f);
    f.put({48, 19, 0.6f}, {52, 22, 0.8f}, Material::Wood);
    f.build();
    const auto by_wall = Ask{f, f.at(50, 50), {mortar()}, {{{50, 50, 0}, 20}}, 15.0f}.covers();
    CHECK(by_wall.empty());
    bool roofed = false, open = false;
    for (const CoverSpot& spot : Ask{f, f.at(50, 17), {mortar()}}.covers()) {
        const bool under = spot.position.x > 48 && spot.position.x < 52;
        CHECK(gives(spot, Protection::Overhead) == under);
        CHECK_FALSE(gives(spot, Protection::Parapet));  // стрелка нет, обещать нечего
        // Под крышей от мин спасает она, а в открытом окопе надо быть ниже земли.
        if (!under) CHECK(spot.position.z + body().at(spot.stance, false).top_m <= 0.01f);
        roofed = roofed || under;
        open = open || !under;
    }
    CHECK(roofed);
    CHECK(open);
}

TEST_CASE("две угрозы: сначала место от обеих, частичное честно названо") {
    Field f = flat();
    f.put({49, 52, 0}, {51, 52.5f, 1.2f});
    const Vec3 enemy{50, 95, 0};
    SUBCASE("есть только камень: от пуль спасает, от мин нет") {
        f.build();
        const auto covers = Ask{f, f.at(50, 48), {shooter(enemy), mortar()}}.covers();
        REQUIRE_FALSE(covers.empty());
        for (const CoverSpot& spot : covers) {
            CHECK(gives(spot, Protection::Parapet));
            CHECK_FALSE(gives(spot, Protection::Trench));
        }
    }
    SUBCASE("окоп дальше камня, но он от всего") {
        f.dig({40, 35}, {60, 36}, -1.1f);
        f.build();
        const auto covers = Ask{f, f.at(50, 48), {shooter(enemy), mortar()}, {}, 30.0f, 20}.covers();
        REQUIRE(covers.size() > 1);
        CHECK(covers.front().position.y < 36);
        CHECK(gives(covers.front(), Protection::Parapet));
        CHECK(gives(covers.front(), Protection::Trench));
        CHECK(covers.back().position.y > 48);
    }
    SUBCASE("стрелки с двух сторон: камень не спасает") {
        f.build();
        CHECK(Ask{f, f.at(50, 48), {shooter(enemy), shooter({50, 5, 0})}}.covers().empty());
    }
}

TEST_CASE("известно только направление: чем оно точнее, тем больше мест") {
    Field f = flat();
    f.put({49, 52, 0}, {51, 52.5f, 1.2f});
    f.build();
    Threat threat = shooter({});
    threat.source.reset();
    threat.direction = {0, 1, 0};
    const auto covers = [&](float error) {
        threat.direction_error_rad = error;
        return Ask{f, f.at(50, 48), {threat}}.covers();
    };
    const auto exact = covers(0.0f);
    REQUIRE_FALSE(exact.empty());
    CHECK(exact.front().position.y < 52);
    const auto fan = covers(0.4f);
    REQUIRE_FALSE(fan.empty());
    for (const CoverSpot& spot : fan) {
        for (const float turn : {-0.4f, -0.2f, 0.0f, 0.2f, 0.4f}) CHECK(f.safe(spot, {50 - 50 * std::sin(turn), 48 + 50 * std::cos(turn), muzzle}));
    }
    CHECK(covers(std::numbers::pi_v<float>).empty());
    CHECK(covers(std::numeric_limits<float>::quiet_NaN()).empty());
    threat.direction = {};
    CHECK(covers(0.0f).empty());  // совсем неизвестно откуда: камень не поможет
}

TEST_CASE("осветительная мина сверху не отменяет укрытие от стрелка и не требует крыши") {
    Field f = flat();
    f.put({49, 52, 0}, {51, 52.5f, 1.2f});
    f.dig({40, 35}, {60, 36}, -1.1f);
    f.build();
    Threat flare;
    flare.direction = {0, 0, 1};
    flare.saved_by = {Protection::StandStill, Protection::Trench, Protection::Parapet, Protection::Concealment};
    const Vec3 from = f.at(50, 46);
    const auto alone = Ask{f, from, {flare}}.covers();
    REQUIRE_FALSE(alone.empty());
    for (const CoverSpot& spot : alone) {
        CHECK(spot.position.y < 36);
        CHECK(gives(spot, Protection::Trench));
        CHECK_FALSE(gives(spot, Protection::Concealment));
    }
    const auto both = Ask{f, from, {shooter({50, 95, 0}), flare}, {}, 30.0f, 20}.covers();
    REQUIRE(both.size() > 1);
    CHECK(both.front().position.y < 36);
    CHECK(gives(both.front(), Protection::Trench));
    CHECK(gives(both.front(), Protection::Parapet));
    CHECK(both.back().position.y > 46);  // камень спасает от стрелка, но не от света
    CHECK(gives(both.back(), Protection::Parapet));
    CHECK_FALSE(gives(both.back(), Protection::Trench));
}

TEST_CASE("преграда у самого врага бойца не укрывает") {
    Field f = flat();
    f.put({48, 88, 0}, {52, 88.5f, 2});
    f.build();
    CHECK(Ask{f, f.at(50, 50), {shooter({50, 90, 0})}}.covers().empty());
}

TEST_CASE("карта прототипа: каждое место из ответа боец мог знать, оно закрыто и до него можно дойти") {
    const Field& f = prototype();
    Random random(11, 1);
    int spots = 0, empty = 0;
    for (int i = 0; i < 60; ++i) {
        const Vec3 from = random_place(f, random, 2, 98);
        const Vec3 enemy = random_place(f, random, 2, 98);
        if (f.touches(ground(from), 0.25f) || length(from - enemy) < 15.0f) continue;
        CAPTURE(from.x); CAPTURE(from.y); CAPTURE(enemy.x); CAPTURE(enemy.y);
        Ask ask{f, from, {shooter(enemy)}};
        if (random.chance(0.5f)) ask.familiar = {{f.at(66, 34), 6}, {f.at(26, 31), 6}};
        const auto covers = ask.covers();
        empty += covers.empty() ? 1 : 0;
        float before = 0.0f;
        for (const CoverSpot& spot : covers) {
            ++spots;
            CAPTURE(spot.position.x); CAPTURE(spot.position.y);
            CHECK(f.safe(spot, enemy + Vec3{0, 0, muzzle}));
            CHECK(spot.path_length_m >= before);
            before = spot.path_length_m;
            if (spot.is_current) continue;
            CHECK(f.could_know(spot.position, ask.eye(), ask.familiar));
            CHECK(spot.path_length_m <= ask.max_distance_m);
            const auto path = f.navigation->find_path({from, spot.position});
            REQUIRE(path);
            const auto walked = f.walk(from, *path);
            REQUIRE(walked);
            // find_path может обойти подъём, но не дальше, чем стоит сам подъём: на этой карте по прямой их не больше пяти метров.
            CHECK(*walked >= spot.path_length_m * 0.94f);
            CHECK(*walked <= spot.path_length_m * 1.06f + 5.0f * number("climb_cost"));
        }
    }
    CHECK(spots > 50);
    CHECK(empty > 0);
}

TEST_CASE("из нескольких потоков ответ тот же") {
    const Field& f = prototype();
    const Ask ask{f, f.at(50, 40), {shooter(f.at(14, 88)), mortar()}, {{f.at(66, 34), 6}}};
    const auto covers = ask.covers();
    const auto path = f.navigation->find_path({f.at(50, 40), f.at(79, 25)});
    REQUIRE_FALSE(covers.empty());
    std::vector<int> wrong(4, 0);
    std::vector<std::thread> threads;
    for (int& each : wrong) {
        threads.emplace_back([&] {
            for (int i = 0; i < 20; ++i) {
                if (!same(ask.covers(), covers) || f.navigation->find_path({f.at(50, 40), f.at(79, 25)}) != path) ++each;
            }
        });
    }
    for (std::thread& thread : threads) thread.join();
    CHECK(wrong == std::vector<int>(4, 0));
}
