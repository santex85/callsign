// Когда бойцы ищут укрытия: прежний список до секунды, срочный поиск сразу, очередь в больших боях.
#include <algorithm>
#include <array>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <stdexcept>
#include <utility>
#include <vector>

#include "callsign/loop/battle.hpp"
#include "doctest/doctest.h"
#include "lively_parts.hpp"

using namespace callsign;

namespace {

// Бойцы стоят рядом по x, через два метра. По месту и узнаём, кто спрашивает: номера в запросах нет.
constexpr float kGap = 2.0f;
int who(Vec3 position) { return static_cast<int>(std::lround(position.x / kGap)); }

struct Search {
    Tick tick;
    int fighter;
    auto operator<=>(const Search&) const = default;
};
struct Choice {
    Tick tick;
    int fighter;
    std::vector<CoverSpot> covers;
};

// Чем управляет проверка и что она записала.
struct Script {
    std::function<float(int, Tick)> danger = [](int, Tick) { return 0.5f; };  // меньше нуля: угроз нет
    std::function<std::vector<Threat>(Tick)> threats;  // если задано, вместо одной угрозы с севера
    std::function<bool(int, Tick)> alarm = [](int, Tick) { return false; };   // память сообщила о резкой опасности
    std::function<bool(int, Tick)> shot_at = [](int, Tick) { return false; }; // пуля прошла рядом, боец узнает через шаг
    std::function<Vec3(Vec3, Tick)> walk = [](Vec3 p, Tick) { return p; };

    std::mutex lock;
    std::vector<std::uint32_t> saves_from;  // что ответит поиск про дальнее место
    std::vector<Protection> gives;
    std::function<std::vector<CoverSpot>(const CoverQuery&)> cover;  // если задано, отвечает вместо двух обычных мест

    Tick now = 0;
    std::vector<Search> searches;
    std::vector<Choice> choices;

    std::vector<Tick> searched(int fighter) const {
        std::vector<Tick> ticks;
        for (const Search& s : searches) {
            if (s.fighter == fighter) ticks.push_back(s.tick);
        }
        return ticks;
    }
    std::map<Tick, int> per_tick() const {
        std::map<Tick, int> count;
        for (const Search& s : searches) ++count[s.tick];
        return count;
    }
    bool decided(int fighter, Tick tick) const {
        return std::any_of(choices.begin(), choices.end(), [&](const Choice& c) { return c.fighter == fighter && c.tick == tick; });
    }
};

struct ScriptedKnowledge final : KnowledgePart {
    Script* script;
    explicit ScriptedKnowledge(Script& s) : script(&s) {}
    KnowledgeResult update(const KnowledgeInput& in) const override {
        KnowledgeResult result{in.previous, false};
        const int id = who(in.self.position);
        result.knowledge.threats.clear();
        if (const float danger = script->danger(id, in.clock.tick); danger >= 0.0f) {
            Threat threat;
            threat.direction = {0, 1, 0};
            threat.confidence = 1.0f;
            threat.danger = danger;
            result.knowledge.threats.push_back(threat);
        }
        if (script->threats && !result.knowledge.threats.empty()) result.knowledge.threats = script->threats(in.clock.tick);
        result.sharp_danger = script->alarm(id, in.clock.tick);
        return result;
    }
};

// Два места: на пять метров севернее и ровно под бойцом.
struct RecordingNavigation final : callsign::Navigation {
    Script* script;
    explicit RecordingNavigation(Script& s) : script(&s) {}
    std::optional<std::vector<Vec3>> find_path(const PathQuery& query) const override { return std::vector{query.to}; }
    std::vector<CoverSpot> find_cover(const CoverQuery& query) const override {
        const std::lock_guard guard(script->lock);
        script->searches.push_back({script->now, who(query.from)});
        if (script->cover) return script->cover(query);
        CoverSpot here, there;
        here.position = query.from;
        here.is_current = true;
        there.position = query.from + Vec3{0, 5, 0};
        there.path_length_m = 7.0f;
        there.saves_from = script->saves_from;
        there.gives = script->gives;
        return {here, there};
    }
};

struct RecordingDecision final : DecisionPart {
    Script* script;
    explicit RecordingDecision(Script& s) : script(&s) {}
    Decision decide(const DecisionInput& in) const override {
        const std::lock_guard guard(script->lock);
        script->choices.push_back({in.clock.tick, static_cast<int>(in.self.id.value), {in.covers.begin(), in.covers.end()}});
        return {};
    }
};

struct Walk final : Actions {
    Script* script;
    explicit Walk(Script& s) : script(&s) {}
    ActionResult advance(const ActionInput& in) const override {
        ActionResult result{in.self.pose, in.self.loadout, in.progress, {}, {}};
        result.pose.position = script->walk(in.self.pose.position, in.clock.tick);
        return result;
    }
};

struct ScriptedFire final : Ballistics {
    Script* script;
    explicit ScriptedFire(Script& s) : script(&s) {}
    BallisticsResult advance(const BallisticsInput& in) const override {
        BallisticsResult result{in.previous, {}};
        for (const Body& body : in.world.bodies) {
            if (script->shot_at(static_cast<int>(body.id.value), in.clock.tick)) {
                result.events.push_back({std::nullopt, NearMiss{body.id, {}, {}, {}, 1.0f}});
            }
        }
        return result;
    }
};

LoopStats play(Script& script, int fighters, Tick ticks, LoopSettings settings = {}) {
    Parts parts = lively::make_parts();
    parts.knowledge = std::make_unique<ScriptedKnowledge>(script);
    parts.navigation = std::make_unique<RecordingNavigation>(script);
    parts.decision = std::make_unique<RecordingDecision>(script);
    parts.actions = std::make_unique<Walk>(script);
    parts.ballistics = std::make_unique<ScriptedFire>(script);
    BattleSetup setup;
    for (int i = 0; i < fighters; ++i) {
        FighterSpec fighter;
        fighter.side = i < fighters / 2 ? Side::Ours : Side::Theirs;
        fighter.pose.position = {static_cast<float>(i) * kGap, 0, 0};
        setup.fighters.push_back(fighter);
    }
    Battle battle(std::move(setup), std::move(parts), lively::make_catalog(), settings);
    for (script.now = 1; script.now <= ticks; ++script.now) battle.step();
    std::sort(script.searches.begin(), script.searches.end());
    return battle.stats();
}

}  // namespace

TEST_CASE("без резкой опасности боец решает по прежнему списку, но не дольше секунды") {
    Script script;
    const LoopStats stats = play(script, 1, 200);
    const std::vector<Tick> ticks = script.searched(0);
    REQUIRE(ticks.size() > 5);
    CHECK(ticks.front() == 1);
    for (std::size_t i = 1; i < ticks.size(); ++i) {
        CHECK(ticks[i] - ticks[i - 1] >= 15);
        CHECK(ticks[i] - ticks[i - 1] <= 21);  // решает раз в 7 шагов, список до 20 шагов
    }
    CHECK(script.choices.size() > 2 * ticks.size());
    for (const Choice& choice : script.choices) CHECK(choice.covers.size() == 2);
    CHECK(stats.cover_searches == ticks.size());
    CHECK(stats.cover_reused == script.choices.size() - ticks.size());
}

TEST_CASE("при резкой опасности боец ищет укрытие в тот же шаг, каким бы свежим ни был список") {
    SUBCASE("пуля прошла рядом") {
        Script script;
        script.shot_at = [](int, Tick tick) { return tick == 29 || tick == 30 || tick == 60; };
        play(script, 1, 70);
        const auto ticks = script.searched(0);
        for (const Tick tick : {30, 31, 61}) CHECK(std::count(ticks.begin(), ticks.end(), tick) == 1);
    }
    SUBCASE("о ней сообщила память") {
        Script script;
        script.alarm = [](int, Tick tick) { return tick == 33 || tick == 34; };
        play(script, 1, 40);
        const auto ticks = script.searched(0);
        for (const Tick tick : {33, 34}) CHECK(std::count(ticks.begin(), ticks.end(), tick) == 1);
    }
}

TEST_CASE("угрозы пропали и появились снова: список ищется заново, а без угроз не ищется") {
    Script script;
    script.danger = [](int, Tick tick) { return tick >= 10 && tick < 20 ? -1.0f : 0.5f; };
    play(script, 1, 40);
    const auto ticks = script.searched(0);
    REQUIRE(ticks.size() >= 2);
    CHECK(ticks[0] == 1);
    CHECK(ticks[1] >= 20);
    for (const Choice& choice : script.choices) {
        if (choice.tick >= 10 && choice.tick < 20) CHECK(choice.covers.empty());
        if (choice.tick >= 20) CHECK(script.searched(0)[1] <= choice.tick);
    }
}

TEST_CASE("сдвинувшийся боец ищет заново, а чуть сдвинувшийся помнит, где он") {
    Script script;
    float step = 0.0f;
    script.walk = [&](Vec3 p, Tick) { return p + Vec3{0, step, 0}; };
    SUBCASE("идёт") {
        step = 0.15f;  // за семь шагов метр
        play(script, 1, 60);
        for (const Choice& choice : script.choices) {
            const auto ticks = script.searched(0);
            CHECK(std::count(ticks.begin(), ticks.end(), choice.tick) == 1);
        }
    }
    SUBCASE("переступил в окопе: из укрытия он от этого не вышел") {
        for (const float shift : {0.03f, 0.045f, 0.0571f, 0.08f}) {
            CAPTURE(shift);
            Script steps;
            steps.walk = [&](Vec3 p, Tick) { return p + Vec3{0, shift, 0}; };
            play(steps, 1, 60);
            for (const Choice& choice : steps.choices) {
                CAPTURE(choice.tick);
                REQUIRE(choice.covers.size() == 2);
                CHECK(choice.covers[0].is_current);
            }
        }
    }
    SUBCASE("сместился на 0,4 м") {
        step = 0.0571f;
        script.now = 0;
        // Поиск за шаг один, и на седьмом его забирает боец под огнём: иначе список обновился бы сразу.
        script.danger = [](int i, Tick tick) { return i == 1 && tick < 7 ? -1.0f : 0.5f; };
        script.shot_at = [](int i, Tick tick) { return i == 1 && tick == 6; };
        LoopSettings settings;
        settings.cover_searches_per_tick = 1;
        play(script, 2, 7, settings);
        const auto last = std::find_if(script.choices.begin(), script.choices.end(), [](const Choice& c) { return c.fighter == 0 && c.tick == 7; });
        REQUIRE(last != script.choices.end());
        CHECK(script.searched(0) == std::vector<Tick>{1});
        REQUIRE(last->covers.size() == 2);
        CHECK_FALSE(last->covers[0].is_current);
        CHECK(last->covers[0].path_length_m == doctest::Approx(0.343f).epsilon(0.01));
        CHECK(last->covers[1].path_length_m == doctest::Approx(7.0f - 0.343f).epsilon(0.01));
    }
}

TEST_CASE("в прежнем списке номера угроз нынешние, а от новой и от сместившейся угрозы место спасать не обещает") {
    const auto threat = [](std::uint32_t type, float angle, float error) {
        Threat t;
        t.type = {type};
        t.direction = {std::sin(angle), std::cos(angle), 0};
        t.direction_error_rad = error;
        return t;
    };
    const Threat north = threat(0, 0.0f, 0.1f), east = threat(0, 1.5f, 0.1f), mine = threat(1, 0.0f, 0.0f);
    Script script;
    script.saves_from = {0, 2};  // от north и mine, но не от east
    std::vector<Threat> later;
    script.threats = [&](Tick tick) { return tick == 1 ? std::vector{north, east, mine} : later; };
    std::vector<std::uint32_t> expected;
    SUBCASE("переставились") { later = {mine, east, north}, expected = {0, 2}; }
    SUBCASE("одна ушла") { later = {east, north}, expected = {1}; }
    SUBCASE("появилась новая") { later = {threat(0, 3.0f, 0.1f), north}, expected = {1}; }
    SUBCASE("сместилась в пределах ошибки") { later = {threat(0, 0.08f, 0.02f)}, expected = {0}; }
    SUBCASE("сместилась дальше ошибки") { later = {threat(0, 0.15f, 0.5f)}, expected = {}; }
    SUBCASE("оттуда же, но другого вида") { later = {threat(2, 0.0f, 0.1f)}, expected = {}; }
    // Поиск за шаг один, и на седьмом его забирает боец под огнём: иначе при новой угрозе список обновился бы сразу.
    script.danger = [](int i, Tick tick) { return i == 1 && tick < 7 ? -1.0f : 0.5f; };
    script.shot_at = [](int i, Tick tick) { return i == 1 && tick == 6; };
    LoopSettings settings;
    settings.cover_searches_per_tick = 1;
    play(script, 2, 7, settings);
    CHECK(script.searched(0) == std::vector<Tick>{1});
    REQUIRE(script.choices.back().tick == 7);
    REQUIRE(script.choices.back().covers.size() == 2);
    CHECK(script.choices.back().covers[1].saves_from == expected);
    CHECK(script.choices.front().covers[1].saves_from == script.saves_from);
}

namespace {

Threat bullets(float angle, std::vector<Protection> saved_by = {Protection::Parapet}) {
    Threat threat;
    threat.direction = {std::sin(angle), std::cos(angle), 0};
    threat.direction_error_rad = 0.1f;
    threat.saved_by = std::move(saved_by);
    return threat;
}

}  // namespace

TEST_CASE("появилась угроза, от которой укрытие не искали: список обновляется при первом же решении") {
    Script script;
    script.threats = [](Tick tick) { return tick < 5 ? std::vector{bullets(0.0f)} : std::vector{bullets(0.0f), bullets(1.5f)}; };
    SUBCASE("с другой стороны") {
        play(script, 1, 7);
        CHECK(script.searched(0) == std::vector<Tick>{1, 7});
    }
    SUBCASE("та же, чуть уточнилась") {
        script.threats = [](Tick tick) { return std::vector{bullets(tick < 5 ? 0.0f : 0.05f)}; };
        play(script, 1, 7);
        CHECK(script.searched(0) == std::vector<Tick>{1});
    }
    SUBCASE("мина под ногами: её обходят, а не прячутся") {
        script.threats = [](Tick tick) {
            return tick < 5 ? std::vector{bullets(0.0f)} : std::vector{bullets(0.0f), bullets(1.5f, {Protection::GoAround})};
        };
        play(script, 1, 7);
        CHECK(script.searched(0) == std::vector<Tick>{1});
    }
}

TEST_CASE("поиск от новой угрозы ждёт очереди: заслону боец пока не верит, окопу верит") {
    Script script;
    script.gives = {Protection::Parapet, Protection::Trench, Protection::Concealment};
    script.threats = [](Tick tick) { return tick < 5 ? std::vector{bullets(0.0f)} : std::vector{bullets(0.0f), bullets(1.5f)}; };
    script.danger = [](int i, Tick tick) { return i == 1 && tick < 7 ? -1.0f : 0.5f; };
    script.shot_at = [](int i, Tick tick) { return i == 1 && tick == 6; };
    LoopSettings settings;
    settings.cover_searches_per_tick = 1;
    play(script, 2, 8, settings);
    CHECK(script.searched(0) == std::vector<Tick>{1, 8});
    for (const Choice& choice : script.choices) {
        if (choice.fighter != 0) continue;
        CAPTURE(choice.tick);
        const auto expected = choice.tick == 7 ? std::vector{Protection::Trench} : script.gives;
        REQUIRE(choice.covers.size() == 2);
        CHECK((choice.covers[1].gives == expected));
    }
}

TEST_CASE("залп по всем: в шаге поисков не больше заданного, все решают сразу, и каждый дожидается поиска") {
    Script script;
    script.shot_at = [](int, Tick tick) { return tick == 50; };
    const LoopStats stats = play(script, 200, 60);
    for (int i = 0; i < 200; ++i) {
        CAPTURE(i);
        CHECK(script.decided(i, 51));  // столбом не стоит никто
        const auto ticks = script.searched(i);
        const auto found = std::find_if(ticks.begin(), ticks.end(), [](Tick t) { return t >= 51; });
        REQUIRE(found != ticks.end());
        CHECK(*found <= 51 + 6);
        CHECK(script.decided(i, *found));  // нашёл и сразу решает по новому списку
    }
    for (const auto& [tick, count] : script.per_tick()) {
        CAPTURE(tick);
        CHECK(count <= 40);
    }
    CHECK(script.per_tick()[51] == 40);
    CHECK(stats.most_cover_searches == 40);
    CHECK(stats.cover_delayed >= 160);
    CHECK(stats.longest_cover_wait <= 6);
}

TEST_CASE("бойцов очень много: поисков в шаге больше, зато ожидание всё равно не длиннее предела") {
    Script script;
    script.shot_at = [](int, Tick tick) { return tick == 50; };
    const LoopStats stats = play(script, 1000, 60);
    CHECK(stats.longest_cover_wait <= 6);
    CHECK(stats.most_cover_searches < 400);  // а не вся тысяча разом
}

TEST_CASE("тот, в кого стреляют, не ждёт, даже когда очередь длинная") {
    Script script;
    script.alarm = [](int, Tick tick) { return tick == 50; };
    const std::set<int> targets{3, 77, 120, 198};
    script.shot_at = [&](int i, Tick tick) { return (tick == 49 || tick == 51 || tick == 54) && targets.contains(i); };
    play(script, 200, 60);
    for (const int i : targets) {
        CAPTURE(i);
        const auto ticks = script.searched(i);
        for (const Tick tick : {50, 52, 55}) CHECK(std::count(ticks.begin(), ticks.end(), tick) == 1);
    }
}

TEST_CASE("первыми ищут те, кому опаснее") {
    Script script;
    script.danger = [](int i, Tick) { return i % 5 == 0 ? 0.9f : 0.3f; };  // таких ровно сорок
    script.alarm = [](int, Tick tick) { return tick == 50; };
    play(script, 200, 60);
    for (const Search& s : script.searches) {
        if (s.tick == 50) CHECK(s.fighter % 5 == 0);
    }
    CHECK(script.per_tick()[50] == 40);
}

TEST_CASE("при равной опасности стороны равны: очередь решает жребий, а не номер") {
    int ours = 0, all = 0;
    for (const Tick volley : {50, 90, 130, 170, 210}) {
        Script script;
        script.shot_at = [&](int, Tick tick) { return tick == volley; };
        play(script, 200, volley + 1);
        for (const Search& s : script.searches) {
            if (s.tick != volley + 1) continue;
            ++all;
            ours += s.fighter < 100;
        }
    }
    CHECK(all == 200);
    CHECK(ours > 70);  // ждём 100, пять обычных отклонений это 32
    CHECK(ours < 130);
}

TEST_CASE("с длинной очередью бой тот же при любом числе потоков") {
    const auto history = [](unsigned threads) {
        LoopSettings settings;
        settings.threads = threads;
        settings.cover_searches_per_tick = 2;
        Battle battle(lively::make_setup(60, 11), lively::make_parts(), lively::make_catalog(), settings);
        std::vector<std::uint64_t> result;
        for (int i = 0; i < 400; ++i) {
            battle.step();
            result.push_back(battle.digest());
        }
        CHECK(battle.stats().cover_delayed > 20);
        CHECK(battle.stats().longest_cover_wait <= settings.cover_wait_ticks);
        return result;
    };
    const auto expected = history(1);
    for (const unsigned threads : {2u, 4u, 8u}) {
        CAPTURE(threads);
        CHECK(history(threads) == expected);
    }
}

TEST_CASE("плохие настройки поиска укрытий отвергаются") {
    const auto with = [](auto change) {
        LoopSettings settings;
        change(settings);
        Battle({}, lively::make_parts(), lively::make_catalog(), settings);
    };
    CHECK_THROWS_AS(with([](LoopSettings& s) { s.cover_max_age_ticks = s.cover_keep_ticks - 1; }), std::invalid_argument);
    CHECK_THROWS_AS(with([](LoopSettings& s) { s.cover_searches_per_tick = 0; }), std::invalid_argument);
    CHECK_THROWS_AS(with([](LoopSettings& s) { s.cover_wait_ticks = 0; }), std::invalid_argument);
    CHECK_THROWS_AS(with([](LoopSettings& s) { s.cover_moved_m = -1.0f; }), std::invalid_argument);
    CHECK_THROWS_AS(with([](LoopSettings& s) { s.cover_near_m = -1.0f; }), std::invalid_argument);
    CHECK_THROWS_AS(with([](LoopSettings& s) { s.cover_exact_rad = -1.0f; }), std::invalid_argument);
}

TEST_CASE("из-за неясного звука сбоку окоп в двух шагах не пропадает из списка") {
    const float far_m = 19.0f, near_m = 2.0f;
    Threat sound = bullets(1.5f);
    sound.direction_error_rad = 0.5f;
    const Threat seen = bullets(0.0f);
    const auto at = [](float path_m, std::vector<std::uint32_t> saves_from) {
        CoverSpot spot;
        spot.position = {0, -path_m, 0};
        spot.path_length_m = path_m;
        spot.saves_from = std::move(saves_from);
        return spot;
    };
    Script script;
    float full_m = far_m;
    std::vector<CoverQuery> queries;
    std::vector<std::vector<Threat>> asked;  // в запросе только ссылка на угрозы
    script.cover = [&](const CoverQuery& query) -> std::vector<CoverSpot> {
        queries.push_back(query);
        asked.emplace_back(query.threats.begin(), query.threats.end());
        return query.threats.size() == 2 ? std::vector{at(full_m, {0, 1})} : std::vector{at(near_m, {0})};
    };
    script.threats = [&](Tick) { return std::vector{sound, seen}; };
    SUBCASE("закрытое от всех далеко: есть и ближнее, от кого оно, сказано верно") {
        play(script, 1, 1);
        REQUIRE(asked.size() == 2);
        REQUIRE(asked[1].size() == 1);
        CHECK(asked[1][0].direction_error_rad == seen.direction_error_rad);
        REQUIRE(script.choices.front().covers.size() == 2);
        CHECK(script.choices.front().covers[0].path_length_m == far_m);
        CHECK(script.choices.front().covers[1].path_length_m == near_m);
        CHECK(script.choices.front().covers[1].saves_from == std::vector<std::uint32_t>{1});
    }
    SUBCASE("закрытое от всех близко: дальше него не ищет") {
        full_m = 3.0f;
        play(script, 1, 1);
        REQUIRE(queries.size() == 2);
        CHECK(queries[1].max_distance_m == full_m);
    }
    SUBCASE("уже сидит в закрытом от всех: второй раз не ищет") {
        full_m = 0.0f;
        play(script, 1, 1);
        CHECK(queries.size() == 1);
    }
    SUBCASE("обе стороны известны точно: укрытие нужно от обеих") {
        script.threats = [&](Tick) { return std::vector{bullets(1.5f), seen}; };
        play(script, 1, 1);
        CHECK(queries.size() == 1);
    }
    SUBCASE("предел поисков на шаг общий: второму месту в нём не хватило") {
        LoopSettings settings;
        settings.cover_searches_per_tick = 1;
        play(script, 1, 1, settings);
        CHECK(queries.size() == 1);
    }
    SUBCASE("обе неясны: выбрать главную нельзя, ищет от обеих") {
        script.threats = [&](Tick) { return std::vector{sound, sound}; };
        play(script, 1, 1);
        CHECK(queries.size() == 1);
    }
}
