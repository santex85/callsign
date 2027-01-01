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

// Не видно ни самой коробки, ни воздуха и земли на её месте: смотрим часто и с запасом.
bool hidden(const Field& f, Vec3 eye, const Box& box) {
    for (float x = box.low.x - 0.3f; x <= box.high.x + 0.3f; x += 0.1f) {
        for (float y = box.low.y - 0.3f; y <= box.high.y + 0.3f; y += 0.1f) {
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
                const Vec3 p = random_place(open, random, 36, 62);
                const bool along = random.chance(0.5f);
                const Box box{{p.x, p.y, -2}, {p.x + (along ? 2.0f : 0.3f), p.y + (along ? 0.3f : 2.0f), 2}};
                if (!hidden(open, ask.eye(), box)) continue;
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
    const auto ask = [](bool wall, std::vector<FamiliarArea> familiar) {
        Field f = flat();
        f.put({45, 50, 0}, {55, 50.3f, 1.2f});
        f.put({30, 60, 0}, {70, 60.5f, 3}, Material::Foliage);
        if (wall) f.put({30, 61, 0}, {70, 61.3f, 3});
        f.build();
        return Ask{f, f.at(50, 40), {shooter({50, 90, 0})}, std::move(familiar)}.covers();
    };
    const auto open = ask(false, {}), secret = ask(true, {}), known = ask(true, {{{50, 61, 0}, 25}});
    REQUIRE_FALSE(open.empty());
    CHECK(open.front().can_return_fire);
    CHECK(same(secret, open));
    REQUIRE_FALSE(known.empty());
    for (const CoverSpot& spot : known) CHECK_FALSE(spot.can_return_fire);
}

TEST_CASE("длина пути: мешает только та преграда, о которой боец знает") {
    const auto ask = [](bool secret, bool dug, bool known) {
        Field f = flat();
        f.put({45, 60, 0}, {55, 60.3f, 1.2f});
        f.put({40, 50, 0}, {60, 50.5f, 2}, Material::Foliage);
        if (secret && !dug) f.put({42, 51, 0}, {58, 51.3f, 1.5f});
        if (secret && dug) f.dig({42, 51}, {58, 53}, -1.9f);  // такую стенку не взять
        f.build();
        std::vector<FamiliarArea> familiar{{{50, 59, 0}, 3}};
        if (known) familiar.push_back({{50, 52, 0}, 10});
        return Ask{f, f.at(50, 40), {shooter({50, 90, 0})}, std::move(familiar)}.covers();
    };
    const auto nearest = [](const std::vector<CoverSpot>& spots) {
        float best = 1000.0f;
        for (const CoverSpot& spot : spots) {
            if (spot.position.y > 55.0f) best = std::min(best, spot.path_length_m);
        }
        return best;
    };
    const auto open = ask(false, false, false);
    REQUIRE_FALSE(open.empty());
    for (const bool dug : {false, true}) {
        CAPTURE(dug);
        CHECK(same(ask(true, dug, false), open));
        const auto known = ask(true, dug, true);
        REQUIRE_FALSE(known.empty());
        if (!dug) CHECK(nearest(known) > nearest(open) + 2.0f);
    }
}

TEST_CASE("ствол в листве той же высоты: листва видна, ствола боец не знает") {
    const Vec3 enemy{50, 90, 0};
    const auto ask = [&](float trunk_m, std::vector<FamiliarArea> familiar) {
        Field f = flat();
        f.put({48, 50, 0}, {52, 53, 2}, Material::Foliage);
        if (trunk_m > 0.0f) f.put({49, 51, 0}, {51, 51.5f, trunk_m}, Material::Wood);
        f.build();
        return Ask{f, f.at(50, 40), {shooter(enemy)}, std::move(familiar)}.covers();
    };
    CHECK(ask(0, {}).empty());
    CHECK(ask(2, {}).empty());
    CHECK_FALSE(ask(2, {{{50, 51, 0}, 3}}).empty());
    CHECK_FALSE(ask(3, {}).empty());  // торчит над листвой, его видно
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
