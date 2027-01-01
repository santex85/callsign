#include <limits>

#include "callsign/contracts/random.hpp"
#include "field.hpp"

using namespace field;

// Неполные места: просят отдельно, идут после полных, и про каждое сказано, от каких угроз оно спасает.
namespace {

constexpr Vec3 up{0, 0, 1.68f};

using Numbers = std::vector<std::uint32_t>;

Ask partial(Ask ask) {
    ask.include_partial = true;
    return ask;
}

bool saves(const CoverSpot& spot, std::uint32_t threat) {
    return std::find(spot.saves_from.begin(), spot.saves_from.end(), threat) != spot.saves_from.end();
}

Threat heard(Vec3 direction, float error) {
    Threat threat = shooter({});
    threat.source.reset();
    threat.direction = direction;
    threat.direction_error_rad = error;
    return threat;
}

}  // namespace

TEST_CASE("стрелки с двух сторон: по просьбе камень отдаём, с каждой стороны от своего стрелка") {
    Field f = flat();
    f.put({49, 52, 0}, {51, 52.5f, 1.2f});
    f.build();
    const Vec3 north{50, 95, 0}, south{50, 5, 0};
    const Ask ask{f, f.at(50, 48), {shooter(north), shooter(south)}};
    CHECK(ask.covers().empty());  // не просили: как раньше
    bool near_side = false, far_side = false;
    Ask all = partial(ask);
    all.familiar.push_back({{50, 52, 0}, 3});
    for (const CoverSpot& spot : all.covers()) {
        CHECK(gives(spot, Protection::Parapet));
        if (spot.position.y < 52) {
            near_side = true;
            CHECK(spot.saves_from == Numbers{0});
            CHECK(f.safe(spot, north + up));
        } else {
            far_side = true;
            CHECK(spot.saves_from == Numbers{1});
            CHECK(f.safe(spot, south + up));
        }
    }
    CHECK(near_side);
    CHECK(far_side);
    SUBCASE("угроза, от которой не прячутся, номера не сдвигает") {
        Threat tripwire;
        tripwire.saved_by.push_back(Protection::GoAround);
        Ask shifted = ask;
        shifted.threats.insert(shifted.threats.begin(), tripwire);
        const auto covers = partial(shifted).covers();
        REQUIRE_FALSE(covers.empty());
        for (const CoverSpot& spot : covers) CHECK(spot.saves_from == Numbers{1});
    }
}

TEST_CASE("окоп в двух шагах не пропадает, когда сбоку слышен второй стрелок") {
    Field f = flat();
    f.dig({30, 21}, {70, 21.5f}, 0.55f);
    f.dig({30, 20}, {70, 21}, -1.1f);
    f.build();
    const Vec3 enemy{50, 77, 0};
    Ask ask{f, f.at(50, 18.5f), {shooter(enemy), heard({-0.95f, 0.32f, 0}, 0.52f)}};
    const auto covers = partial(ask).covers();
    REQUIRE_FALSE(covers.empty());
    CHECK(covers.front().saves_from == Numbers{0, 1});  // дальше по окопу есть место и от обоих
    const auto here = std::find_if(covers.begin(), covers.end(), [](const CoverSpot& spot) { return spot.is_current; });
    REQUIRE(here != covers.end());
    CHECK(here->saves_from == Numbers{0});  // бруствер закрывает его самого, но только от первого
    const auto trench = std::find_if(covers.begin(), covers.end(), [](const CoverSpot& spot) { return !spot.is_current && !saves(spot, 1); });
    REQUIRE(trench != covers.end());
    CHECK(trench->position.y > 20);
    CHECK(trench->path_length_m < 2.5f);
    CHECK(saves(*trench, 0));
    CHECK(f.safe(*trench, enemy + up));
    SUBCASE("и когда просят мало, а полных мест хватает") {
        ask.max_count = 2;
        const auto two = partial(ask).covers();
        REQUIRE(two.size() == 2);
        CHECK(two.front().saves_from == Numbers{0, 1});
        CHECK(two.back().is_current);
    }
}

TEST_CASE("сначала полные места, потом неполные") {
    Field f = flat();
    f.put({49, 52, 0}, {51, 52.5f, 1.2f});
    f.put({40, 40, 0}, {44, 40.3f, 2});  // угол: закрыт с севера и с запада
    f.put({40, 36, 0}, {40.3f, 40, 2});
    f.build();
    const Ask ask{f, f.at(50, 48), {shooter({42, 95, 0}), shooter({3, 38, 0})}, {{{42, 38, 0}, 4}}, 30.0f, 30};
    const auto full = ask.covers();
    REQUIRE_FALSE(full.empty());
    for (const CoverSpot& spot : full) CHECK(spot.saves_from == Numbers{0, 1});
    const auto covers = partial(ask).covers();
    CHECK(covers.front().saves_from == Numbers{0, 1});
    CHECK(covers.back().saves_from.size() == 1);
    CHECK(std::is_sorted(covers.begin(), covers.end(), [](const CoverSpot& a, const CoverSpot& b) { return a.saves_from.size() > b.saves_from.size(); }));
}

TEST_CASE("карта прототипа: неполное место и правда закрывает от названных угроз, и боец мог о нём знать") {
    const Field& f = prototype();
    Random random(12, 1);
    int some = 0;
    for (int i = 0; i < 60; ++i) {
        const Vec3 from = random_place(f, random, 2, 98);
        Ask ask{f, from, {}};
        for (int k = 0; k < 3; ++k) ask.threats.push_back(shooter(random_place(f, random, 2, 98)));
        if (std::any_of(ask.threats.begin(), ask.threats.end(), [&](const Threat& t) { return length(*t.source - from) < 15.0f; })) continue;
        CAPTURE(from.x); CAPTURE(from.y);
        bool partial_now = false;
        for (const CoverSpot& spot : partial(ask).covers()) {
            CAPTURE(spot.position.x); CAPTURE(spot.position.y);
            REQUIRE_FALSE(spot.saves_from.empty());
            CHECK(std::is_sorted(spot.saves_from.begin(), spot.saves_from.end()));
            for (const std::uint32_t threat : spot.saves_from) CHECK(f.safe(spot, *ask.threats.at(threat).source + up));
            if (!spot.is_current) CHECK(f.could_know(spot.position, ask.eye(), {}));
            const bool full = spot.saves_from.size() == ask.threats.size();
            CHECK_FALSE((partial_now && full));
            partial_now = partial_now || !full;
            some += full ? 0 : 1;
        }
    }
    CHECK(some > 50);
}

TEST_CASE("карта прототипа: далёкие полные места не вытесняют ближнее неполное") {
    const Field& f = prototype();
    Random random(13, 1);
    int choices = 0;
    for (int i = 0; i < 250; ++i) {
        Ask ask{f, random_place(f, random, 2, 98), {}};
        const int threats = 2 + i % 3;
        for (int k = 0; k < threats; ++k) ask.threats.push_back(shooter(random_place(f, random, 2, 98)));
        CAPTURE(i);
        ask.max_count = 30;
        const auto is_full = [&](const CoverSpot& spot) { return spot.saves_from.size() == ask.threats.size(); };
        float partial_m = std::numeric_limits<float>::infinity(), full_m = partial_m;
        for (const CoverSpot& spot : partial(ask).covers()) (is_full(spot) ? full_m : partial_m) = std::min(is_full(spot) ? full_m : partial_m, spot.path_length_m);
        if (!(partial_m < full_m) || !std::isfinite(full_m)) continue;
        ++choices;
        for (const std::uint32_t count : {2u, 3u, 4u}) {
            CAPTURE(count);
            ask.max_count = count;
            const auto covers = partial(ask).covers();
            CHECK(covers.size() <= count);
            CHECK(std::any_of(covers.begin(), covers.end(), is_full));
            CHECK_FALSE(std::all_of(covers.begin(), covers.end(), is_full));
        }
    }
    CHECK(choices > 20);
}
