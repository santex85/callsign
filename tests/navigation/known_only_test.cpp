#include <algorithm>

#include "callsign/contracts/random.hpp"
#include "field.hpp"

using namespace field;

// Ответ строится только на том, что боец знает: преграда, которой он не видит, не меняет в нём ничего.
namespace {

bool same(const std::vector<CoverSpot>& a, const std::vector<CoverSpot>& b) {
    return std::equal(a.begin(), a.end(), b.begin(), b.end(), [](const CoverSpot& x, const CoverSpot& y) {
        return x.position == y.position && x.stance == y.stance && x.gives == y.gives && x.path_length_m == y.path_length_m &&
               x.is_current == y.is_current && x.can_return_fire == y.can_return_fire && x.saves_from == y.saves_from;
    });
}

struct Box {
    Vec3 low, high;
};

// Не видно ни самой коробки, ни воздуха и земли на её месте: смотрим часто и чуть шире самой коробки.
bool hidden(const Field& f, Vec3 eye, const Box& box, float margin) {
    for (float x = box.low.x - margin; x <= box.high.x + margin + 0.01f; x += 0.05f) {
        for (float y = box.low.y - margin; y <= box.high.y + margin + 0.01f; y += 0.05f) {
            // Высоту считаем до верха коробки, а не от земли: стенка в окопе торчит над ним.
            const float low = f.terrain->height_at({x, y}) + 0.02f;
            for (int i = 0; i <= 6; ++i) {
                const float z = low + (box.high.z + 0.05f - low) * static_cast<float>(i) / 6.0f;
                if (f.terrain->visibility({eye, {x, y, z}, RayKind::Sight}).visible) return false;
            }
        }
    }
    return true;
}

// Окопы, насыпи, кусты и стенки посреди ровного поля.
Field random_field(Random& random) {
    Field open = flat();
    for (int i = 0; i < 22; ++i) {
        const float x = random.between(35, 62);
        const float y = random.between(35, 62);
        const bool along = random.chance(0.5f);
        const float span = random.between(2, 8);
        const Vec2 q{x + (along ? span : 0.5f), y + (along ? 0.5f : span)};
        if (i < 5) {
            open.dig({x, y}, {q.x + 0.5f, q.y + 0.5f}, i < 3 ? -1.1f : 0.6f);
        } else {
            const float height = random.between(0.5f, 2.4f);
            open.put({x, y, 0}, {q.x, q.y, height}, i < 14 ? Material::Foliage : Material::Concrete);
        }
    }
    open.build();
    return open;
}

Threat random_shooter(Random& random) {
    const float side = random.between(5, 95);
    const float away = random.chance(0.5f) ? 10.0f : 90.0f;
    return shooter({side, away, 0});
}

}  // namespace

TEST_CASE("случайные поля: преграда или яма, которой боец не видит, ответа не меняет") {
    int answered = 0;
    for (std::uint64_t seed = 1; seed <= 30; ++seed) {
        CAPTURE(seed);
        Random random(seed, 1);
        const Field open = random_field(random);
        for (int i = 0; i < 6; ++i) {
            Ask ask{open, random_place(open, random, 38, 62), {}};
            if (i % 3 == 0) ask.stance = Stance::Prone;
            ask.include_partial = i % 2 == 1;
            for (int k = 0; k <= i % 2; ++k) ask.threats.push_back(random_shooter(random));
            const auto before = ask.covers();
            // Прячем стенку, а через раз яму: где не видно, там боец о них не узнает.
            for (int k = 0; k < 40; ++k) {
                Vec3 p = random_place(open, random, 36, 62);
                // Часто ставим её у самого места из ответа: там она могла бы его сдвинуть.
                if (k < 20 && !before.empty()) {
                    const Vec3 spot = before[random.next() % before.size()].position;
                    p.x = spot.x + random.between(-1, 1);
                    p.y = spot.y + random.between(-1, 1);
                }
                const bool along = random.chance(0.5f);
                const Box box{{p.x, p.y, -2}, {p.x + (along ? 2.0f : 0.3f), p.y + (along ? 0.3f : 2.0f), 2}};
                if (!hidden(open, ask.eye(), box, k % 2 == 0 ? 0.0f : 0.3f)) continue;
                Field secret(open.map);
                if (k % 2 == 0) {
                    secret.put(box.low, box.high);
                } else {
                    secret.dig(ground(box.low), ground(box.high), -1.5f);
                }
                secret.build();
                CAPTURE(i);
                CAPTURE(k);
                const Ask again{secret, ask.from, ask.threats, {}, ask.max_distance_m, ask.max_count, ask.stance, ask.include_partial};
                CHECK(same(again.covers(), before));
                answered += before.empty() ? 0 : 1;
                break;
            }
        }
    }
    CHECK(answered > 100);
}

TEST_CASE("ответный огонь: мешает только та стенка, о которой боец знает") {
    // Вдали и рядом с самим местом. Заслон в метр закрывает пригнувшегося едва-едва: стенка за ним не должна закрыть щель.
    for (const Vec2 at : {Vec2{60, 1.2f}, Vec2{50.6f, 1.2f}, Vec2{50.6f, 1.1f}, Vec2{50.6f, 1.0f}}) {
        const float y = at.x, low = at.y;
        CAPTURE(y);
        CAPTURE(low);
        const auto ask = [&](bool wall, std::vector<FamiliarArea> familiar) {
            Field f = flat();
            f.put({45, 50, 0}, {55, 50.3f, low});
            f.put({30, y, 0}, {70, y + 0.5f, 3}, Material::Foliage);
            if (wall) f.put({30, y + 1, 0}, {70, y + 1.3f, 3});
            f.build();
            return Ask{f, f.at(50, 40), {shooter({50, 90, 0})}, std::move(familiar)}.covers();
        };
        const auto open = ask(false, {}), secret = ask(true, {}), known = ask(true, {{{50, y + 1, 0}, 25}});
        REQUIRE_FALSE(open.empty());
        CHECK(std::any_of(open.begin(), open.end(), [](const CoverSpot& spot) { return spot.can_return_fire; }));
        CHECK(same(secret, open));
        REQUIRE_FALSE(known.empty());
        for (const CoverSpot& spot : known) {
            if (spot.position.y < y) CHECK_FALSE(spot.can_return_fire);
        }
    }
}

TEST_CASE("длина пути: мешает только та преграда, о которой боец знает") {
    enum class Secret { None, Wall, Pit, Ditch, Bank };
    const auto ask = [](bool detour, Secret secret, bool known) {
        Field f = flat();
        f.put({45, 60, 0}, {55, 60.3f, 1.2f});
        f.put({30, 50, 0}, {70, 50.5f, 2}, Material::Foliage);
        if (detour) f.put({46, 45, 0}, {57, 45.3f, 1.5f});  // эту видно, прямо не пройти
        if (secret == Secret::Wall) f.put({42, 51, 0}, {58, 51.3f, 1.5f});
        if (secret == Secret::Pit) f.dig({42, 51}, {58, 53}, -1.9f);  // такую стенку не взять
        if (secret == Secret::Ditch) f.dig({42, 51}, {58, 53}, -1.0f);
        if (secret == Secret::Bank) f.dig({42, 51}, {58, 53}, 0.7f);
        f.build();
        std::vector<FamiliarArea> familiar{{{50, 59, 0}, 3}};
        if (known) familiar.push_back({{50, 52, 0}, 10});
        return Ask{f, f.at(50, 40), {shooter({50, 90, 0})}, std::move(familiar), 40.0f, 50}.covers();
    };
    const auto nearest = [](const std::vector<CoverSpot>& spots) {
        float best = 1000.0f;
        for (const CoverSpot& spot : spots) {
            if (spot.position.y > 55.0f) best = std::min(best, spot.path_length_m);
        }
        return best;
    };
    for (const bool detour : {false, true}) {
        CAPTURE(detour);
        const auto open = ask(detour, Secret::None, false);
        REQUIRE(nearest(open) < 100.0f);
        for (const Secret secret : {Secret::Wall, Secret::Pit, Secret::Ditch, Secret::Bank}) {
            CAPTURE(static_cast<int>(secret));
            CHECK(same(ask(detour, secret, false), open));
        }
        CHECK(nearest(ask(detour, Secret::Wall, true)) > nearest(open) + 1.0f);
    }
}

TEST_CASE("ствол в листве той же высоты: листва видна, ствола боец не знает") {
    const Vec3 enemy{50, 90, 0};
    for (const float leaves_m : {2.0f, 1.2f}) {
        CAPTURE(leaves_m);
        const auto ask = [&](float trunk_m, std::vector<FamiliarArea> familiar) {
            Field f = flat();
            f.put({48, 50, 0}, {52, 53, leaves_m}, Material::Foliage);
            if (trunk_m > 0.0f) f.put({49, 51, 0}, {51, 51.5f, trunk_m}, Material::Wood);
            f.build();
            return Ask{f, f.at(50, 40), {shooter(enemy)}, std::move(familiar)}.covers();
        };
        CHECK(ask(0, {}).empty());
        CHECK(ask(leaves_m, {}).empty());
        CHECK_FALSE(ask(leaves_m, {{{50, 51, 0}, 3}}).empty());
        CHECK_FALSE(ask(leaves_m + 1, {}).empty());  // торчит над листвой, его видно
    }
}

TEST_CASE("невидимый ствол у края листвы не сдвигает место рядом с ним") {
    for (const float y : {46.65f, 46.7f, 46.75f, 46.8f, 46.85f, 46.9f}) {
        CAPTURE(y);
        const auto ask = [&](bool trunk) {
            Field f = flat();
            f.put({47, 44, 0}, {47.3f, y, 1.9f});
            f.put({47, y, 0}, {56, y + 2, 2}, Material::Foliage);
            if (trunk) f.put({47.5f, y + 0.02f, 0}, {55, y + 1, 1.5f}, Material::Wood);
            f.build();
            return Ask{f, f.at(52, 38), {shooter({10, 46, 0})}}.covers();
        };
        CHECK(same(ask(true), ask(false)));
    }
}

TEST_CASE("невидимая стенка или насыпь не подсказывает место в кустах") {
    enum class Secret { None, Wall, Bank };
    for (const Secret secret : {Secret::None, Secret::Wall, Secret::Bank}) {
        CAPTURE(static_cast<int>(secret));
        Field f = flat();
        f.put({40, 50, 0}, {60, 50.5f, 2}, Material::Foliage);
        if (secret == Secret::Wall) f.put({40, 50.6f, 0}, {60, 50.9f, 1.5f});
        if (secret == Secret::Bank) f.dig({43, 50.75f}, {57, 51.5f}, 1.2f);
        f.build();
        Threat threat = shooter({50, 90, 0});
        threat.saved_by = {Protection::Concealment, Protection::Parapet};
        CHECK(Ask{f, f.at(70, 40), {threat}}.covers().empty());
        CHECK(Ask{f, f.at(70, 40), {threat}, {{{50, 50, 0}, 3}}}.covers().empty() == (secret == Secret::None));
    }
}

TEST_CASE("знакомая стенка остаётся укрытием, что бы невидимое к ней ни прислонили") {
    enum class Secret { None, Wall, Bank };
    int hid = 0;
    for (const float thick : {0.25f, 0.3f, 0.4f, 0.5f}) {
        for (const float gap : {-0.25f, -0.1f, 0.0f, 0.25f, 0.5f}) {
            for (const float height : {0.6f, 0.9f}) {
                CAPTURE(thick);
                CAPTURE(gap);
                CAPTURE(height);
                const auto scene = [&](Secret secret, float from_y) {
                    Field f = flat();
                    f.put({46, 50, 0}, {58, 50 + thick, 1.5f});
                    f.put({44, 49, 0}, {44.5f, 53.1f, 1.25f}, Material::Foliage);
                    if (secret == Secret::Wall) f.put({47, from_y, 0}, {51, from_y + 0.5f, height});
                    if (secret == Secret::Bank) f.dig({47, from_y}, {51, from_y + 0.5f}, height);
                    f.build();
                    return f;
                };
                const auto ask = [](const Field& f) { return Ask{f, f.at(35, 56), {shooter({49, 10, 0})}, {}, 40.0f, 20}; };
                const Field open = scene(Secret::None, 0);
                const auto before = ask(open).covers();
                REQUIRE_FALSE(before.empty());
                for (const Secret secret : {Secret::Wall, Secret::Bank}) {
                    // Насыпь занимает клетки целиком.
                    const float y = 50 + thick + gap, from_y = secret == Secret::Bank ? std::ceil(y * 4 - 0.001f) / 4 : y;
                    if (from_y < 50 || !hidden(open, ask(open).eye(), {{47, from_y, 0}, {51, from_y + 0.5f, height}}, 0.0f)) continue;
                    CAPTURE(static_cast<int>(secret));
                    const Field leaned = scene(secret, from_y);
                    CHECK(same(ask(leaned).covers(), before));
                    ++hid;
                }
            }
        }
    }
    CHECK(hid > 20);
}

TEST_CASE("место у самого предела расстояния не теряется") {
    Field f = flat();
    f.put({40, 50, 0}, {60, 50.3f, 1.2f});
    f.build();
    for (float y = 20; y < 46; y += 1.7f) {
        CAPTURE(y);
        const auto all = Ask{f, f.at(50, y), {shooter({50, 90, 0})}, {}, 60.0f}.covers();
        REQUIRE_FALSE(all.empty());
        for (const CoverSpot& spot : all) {
            if (spot.is_current) continue;
            const auto near = Ask{f, f.at(50, y), {shooter({50, 90, 0})}, {}, spot.path_length_m + 0.01f}.covers();
            CHECK(std::any_of(near.begin(), near.end(), [&](const CoverSpot& other) { return other.path_length_m == spot.path_length_m; }));
            break;
        }
    }
}

TEST_CASE("известна только сторона: холм, которого боец не видит, ответа не меняет") {
    for (const float wall_m : {0.8f, 1.1f, 1.5f}) {
        CAPTURE(wall_m);
        const auto ask = [&](float hill_m) {
            Field f = flat();
            f.put({40, 50, 0}, {60, 50.3f, wall_m});
            f.put({0, 60, 0}, {100, 60.5f, 12}, Material::Foliage);
            if (hill_m > 0.0f) f.dig({0, 80}, {100, 95}, hill_m);
            f.build();
            Threat threat = shooter({});
            threat.source.reset();
            threat.direction = {0, 1, 0};
            return Ask{f, f.at(50, 40), {threat}}.covers();
        };
        const auto open = ask(0);
        REQUIRE_FALSE(open.empty());
        CHECK(same(ask(2), open));
        CHECK(same(ask(4), open));
    }
}

TEST_CASE("невидимый ствол у поворота дороги не меняет её длину") {
    for (const float x : {44.4f, 44.9f, 45.3f, 45.6f}) {
        for (const float y : {44.0f, 44.6f, 45.35f}) {
            CAPTURE(x);
            CAPTURE(y);
            const auto ask = [&](bool trunk) {
                Field f = flat();
                f.put({45, 60, 0}, {55, 60.3f, 1.2f});
                f.put({46, 45, 0}, {57, 45.3f, 1.5f});  // эту стенку видно, её обходят слева
                f.put({x, y, 0}, {x + 0.35f, y + 0.9f, 2}, Material::Foliage);
                if (trunk) f.put({x + 0.01f, y + 0.01f, 0}, {x + 0.34f, y + 0.89f, 1.98f}, Material::Wood);
                f.build();
                return Ask{f, f.at(50, 40), {shooter({50, 90, 0})}, {{{50, 59, 0}, 3}}, 40.0f, 50}.covers();
            };
            CHECK(same(ask(true), ask(false)));
        }
    }
}

TEST_CASE("где стоит стрелок: названному месту боец верит, неизвестную землю считает вровень с краем своего окопа") {
    for (const float wall_m : {0.8f, 1.1f, 1.5f, 1.9f}) {
        CAPTURE(wall_m);
        const auto ask = [&](float hill_m, bool told, bool known) {
            Field f = flat();
            f.dig({48, 39}, {52, 41}, -1.1f);
            f.put({40, 43, 0}, {60, 43.3f, wall_m});
            f.put({0, 60, 0}, {100, 60.5f, 12}, Material::Foliage);
            if (hill_m > 0.0f) f.dig({0, 80}, {100, 95}, hill_m);
            f.build();
            Threat threat = shooter({50, 90, hill_m});
            threat.direction = {0, 1, 0};
            if (!told) threat.source.reset();
            std::vector<FamiliarArea> familiar;
            if (known) familiar.push_back({{50, 90, 0}, 4});
            return Ask{f, f.at(50, 40), {threat}, std::move(familiar)}.covers();
        };
        CHECK(same(ask(0, false, false), ask(0, false, true)));
        CHECK(same(ask(4, true, false), ask(4, true, true)));
    }
}

TEST_CASE("случайные поля: порядок угроз ответа не меняет") {
    int answered = 0;
    for (std::uint64_t seed = 1; seed <= 30; ++seed) {
        CAPTURE(seed);
        Random random(seed, 2);
        const Field f = random_field(random);
        for (std::uint32_t i = 0; i < 8; ++i) {
            CAPTURE(i);
            Ask ask{f, random_place(f, random, 38, 62), {}};
            ask.include_partial = i % 2 == 1;
            const std::uint32_t count = 2 + i % 3;
            for (std::uint32_t k = 0; k < count; ++k) ask.threats.push_back(random_shooter(random));
            const auto first = ask.covers();
            answered += first.empty() ? 0 : 1;
            std::reverse(ask.threats.begin(), ask.threats.end());
            auto second = ask.covers();
            for (CoverSpot& spot : second) {
                for (auto& number : spot.saves_from) number = count - 1 - number;
                std::sort(spot.saves_from.begin(), spot.saves_from.end());
            }
            CHECK(same(second, first));
        }
    }
    CHECK(answered > 150);
}
