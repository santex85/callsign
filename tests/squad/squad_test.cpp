#include "callsign/squad/squad.hpp"

#include <algorithm>
#include <array>
#include <set>

#include "../navigation/field.hpp"

using namespace callsign;

namespace {

const ParameterTable& numbers() {
    static const ParameterTable table = make_data()->load_parameters(std::filesystem::path(CALLSIGN_DATA_DIR) / "squad/numbers.toml");
    return table;
}
float number(const char* name) { return static_cast<float>(numbers().at(name).value); }

// Отделение на поле. Командиру всегда известно, где свои. Сами бойцы послушно бегут, куда сказано, и больше ничего.
struct Drill {
    static constexpr int ticks = 20;  // командира спрашивают раз в секунду
    field::Field field = field::flat();
    std::unique_ptr<SquadPart> part;
    SquadSpec squad{{}, {OrderKind::Take, {50, 90, 0}, 5.0f, RiskLimit::Normal}};
    std::vector<Vec3> places;
    std::vector<Order> orders;
    std::vector<std::optional<Condition>> known;  // что командир знает о состоянии каждого
    std::vector<Contact> enemies;
    std::vector<Threat> threats;
    std::set<std::size_t> deaf;
    std::size_t commander = 0;
    float mate_error_m = 0.0f;  // насколько неточно он помнит, где свои
    Character character;
    FighterState state;
    SquadPlan plan;
    CommandVoice voice;
    Tick tick = 0;
    std::vector<OrderGiven> said;

    explicit Drill(std::uint32_t count = 8) {
        for (std::uint32_t i = 0; i < count; ++i) {
            squad.members.push_back({i});
            places.push_back({36.0f + 4.0f * static_cast<float>(i), 10, 0});
        }
        orders.resize(count);
        known.resize(count, Condition::Active);
        field.build();
        part = make_squad(*field.terrain, *field.navigation, field::body(), numbers());
    }

    CommandResult ask(std::size_t who) const {
        Body self;
        self.id = squad.members[who];
        self.pose.position = places[who];
        Knowledge knowledge;
        knowledge.threats = threats;
        knowledge.contacts = enemies;
        for (std::size_t i = 0; i < places.size(); ++i) {
            if (i == who) continue;
            Contact mate;
            mate.subject = squad.members[i];
            mate.side = self.side;
            mate.last_position = places[i];
            mate.confidence = 1.0f;
            mate.position_error_m = mate_error_m;
            mate.condition = known[i];
            knowledge.contacts.push_back(mate);
        }
        return part->command({{tick, ticks}, {1, 1}, self, character, state, knowledge, squad, plan, voice});
    }

    void second() {
        tick += ticks;
        CommandResult result = ask(commander);
        plan = std::move(result.plan);
        said = std::move(result.orders);
        for (const OrderGiven& given : said) {
            if (!deaf.contains(given.target.value)) orders[given.target.value] = given.order;
        }
        for (std::size_t i = 0; i < places.size(); ++i) {
            if (orders[i].kind != OrderKind::Take) continue;
            const Vec3 way = orders[i].place - places[i];
            const float metres = std::hypot(way.x, way.y);
            if (metres > orders[i].radius_m) places[i] = places[i] + way * std::min(1.0f, 4.3f / metres);
        }
    }

    void enemy_at(Vec3 place) {
        Contact enemy;
        enemy.subject = FighterId{100};
        enemy.side = Side::Theirs;
        enemy.last_position = place;
        enemy.confidence = 1.0f;
        enemies.assign(1, enemy);
    }

    std::set<std::size_t> running() const {
        std::set<std::size_t> who;
        for (std::size_t i = 0; i < orders.size(); ++i) {
            if (orders[i].kind == OrderKind::Take) who.insert(i);
        }
        return who;
    }

    // Ждёт начала рывка. Возвращает, сколько секунд прошло, или 60, если его не было.
    int until_bound() {
        for (int s = 1; s < 60; ++s) {
            second();
            if (!running().empty()) return s;
        }
        return 60;
    }
    void until_covering() {
        for (int s = 0; s < 60 && !running().empty(); ++s) second();
    }
};

}  // namespace

TEST_CASE("врага не видно: командир ведёт всех к цели и не повторяет без нужды") {
    Drill drill;
    drill.second();
    CHECK(drill.said.size() == 8);
    for (const OrderGiven& given : drill.said) {
        CHECK(given.order.kind == OrderKind::Take);
        CHECK(given.order.place == drill.squad.task.place);
        CHECK(given.from == Vec3{36, 10, 0});
        CHECK(given.audible_radius_m == number("voice_m"));
        CHECK(given.reason == OrderReason::NoEnemyKnown);
    }
    std::size_t words = 0;
    for (int s = 1; s < static_cast<int>(number("repeat_s")); ++s) {
        drill.second();
        words += drill.said.size();
    }
    CHECK(words == 0);
    drill.second();
    CHECK(drill.said.size() == 8);
}

TEST_CASE("восемь против двоих на ровном поле: рывок только после огня, группы чередуются и доходят") {
    Drill drill;
    drill.enemy_at({50, 95, 0});
    std::set<std::size_t> before;
    int bounds = 0;
    for (; bounds < 40; ++bounds) {
        drill.until_covering();
        const std::vector<Vec3> start = drill.places;
        const int waited = drill.until_bound();
        if (waited == 60) break;
        CHECK(static_cast<float>(waited) + 1.0f >= number("pin_s"));
        const std::set<std::size_t> now = drill.running();
        CHECK(now.size() <= 4);
        for (const std::size_t i : now) {
            CHECK_FALSE(before.contains(i));
            const Order& order = drill.orders[i];
            if (order.place == drill.squad.task.place) continue;
            CHECK(order.place.y - start[i].y >= number("bound_least_m"));
            CHECK(order.radius_m == number("landing_m"));
        }
        if (bounds == 0) CHECK_FALSE(now.contains(0));  // первой идёт половина без командира
        before = now;
    }
    CHECK(bounds >= 8);
    CHECK(bounds < 40);
    for (const Vec3& place : drill.places) CHECK(std::hypot(place.x - 50, place.y - 90) <= 5.0f);
}

TEST_CASE("причина каждого приказа видна") {
    Drill drill;
    drill.enemy_at({50, 95, 0});
    bool bound = false;
    for (int s = 0; s < 40; ++s) {
        drill.second();
        for (const OrderGiven& given : drill.said) {
            const bool runs = given.order.kind == OrderKind::Take;
            bound = bound || runs;
            if (runs) CHECK(given.reason == OrderReason::EnemyQuiet);
            else CHECK((given.reason == OrderReason::PinEnemy || given.reason == OrderReason::CoverBound));
            if (!bound) CHECK(given.reason == OrderReason::PinEnemy);
        }
    }
    CHECK(bound);
}

TEST_CASE("половины делятся на левую и правую, полосы не пересекаются") {
    Drill drill;
    std::ranges::swap(drill.places[0], drill.places[5]);  // командир стоит справа, по старшинству он первый
    drill.enemy_at({50, 95, 0});
    drill.until_bound();
    CHECK(drill.running() == std::set<std::size_t>{1, 2, 3, 5});
    std::vector<std::pair<float, float>> from_to;
    for (const std::size_t i : drill.running()) from_to.push_back({drill.places[i].x, drill.orders[i].place.x});
    std::ranges::sort(from_to);
    for (std::size_t i = 1; i < from_to.size(); ++i) CHECK(from_to[i].second - from_to[i - 1].second >= number("landing_m"));
}

TEST_CASE("пока пули ложатся рядом с командиром, рывка нет") {
    Drill drill;
    drill.enemy_at({50, 95, 0});
    for (int s = 0; s < 40; ++s) {
        drill.enemies[0].fired_at_me = drill.tick;
        drill.second();
        CHECK(drill.running().empty());
    }
    CHECK(drill.until_bound() <= static_cast<int>(number("quiet_s")) + 1);
}

TEST_CASE("непонятно чья пуля: рядом свои, значит свой, далеко от своих, значит враг") {
    const auto starts_to_cover = [](Vec3 shooter, std::optional<Side> side) {
        Drill drill;
        drill.enemy_at(shooter);
        drill.enemies[0].subject.reset();
        drill.enemies[0].side = side;
        drill.enemies[0].fired_at_me = 0;
        for (int s = 0; s < 5; ++s) drill.second();
        return drill.running().empty();
    };
    CHECK(starts_to_cover({50, 60, 0}, std::nullopt));
    CHECK_FALSE(starts_to_cover({50, 20, 0}, std::nullopt));
    CHECK(starts_to_cover({50, 20, 0}, Side::Theirs));
    CHECK_FALSE(starts_to_cover({50, 60, 0}, Side::Ours));
}

TEST_CASE("непонятно чья пуля, а свой, которого давно не видели, мог туда дойти: не враг") {
    Drill drill;
    drill.enemy_at({50, 60, 0});
    drill.enemies[0].subject.reset();
    drill.enemies[0].side.reset();
    drill.enemies[0].fired_at_me = 0;
    drill.mate_error_m = 40.0f;
    for (int s = 0; s < 5; ++s) drill.second();
    CHECK(drill.running().size() == 8);
}

TEST_CASE("врагов двое и место каждого прыгает: точку для огня командир без нужды не меняет") {
    Drill drill;
    drill.enemy_at({35, 95, 0});
    drill.enemies.push_back(drill.enemies[0]);
    drill.enemies[1].subject = FighterId{101};
    Random random(1, 1);
    const auto jump = [&](Vec3 place) { return place + Vec3{random.between(-8.0f, 8.0f), random.between(-8.0f, 8.0f), 0}; };
    int changes = 0;
    Vec3 aim;
    for (int s = 0; s < 60; ++s) {
        drill.enemies[0].last_position = jump({35, 85, 0});
        drill.enemies[1].last_position = jump({65, 85, 0});
        drill.enemies[0].position_error_m = drill.enemies[1].position_error_m = 8.0f;
        drill.enemies[0].fired_at_me = drill.tick;  // под огнём рывков нет, вся смена приказов только из-за точки
        drill.second();
        for (const OrderGiven& given : drill.said) {
            if (given.order.kind != OrderKind::Cover || given.order.place == aim) continue;
            aim = given.order.place;
            ++changes;
        }
    }
    CHECK(changes >= 1);
    CHECK(changes <= 2);

    // Врагов там больше нет, есть в другом месте: меняет, но не сразу.
    drill.enemies.pop_back();
    drill.enemies[0].last_position = {80, 60, 0};
    for (int s = 0; s <= static_cast<int>(number("repeat_s")); ++s) drill.second();
    CHECK(drill.orders[7].place == Vec3{80, 60, 0});
}

TEST_CASE("свои пули рядом с командиром рывку не мешают") {
    Drill drill;
    drill.enemy_at({50, 95, 0});
    Contact own = drill.enemies[0];
    own.subject.reset();
    own.side = Side::Ours;
    drill.enemies.push_back(own);
    for (int s = 0; s < 20; ++s) {
        drill.enemies[1].fired_at_me = drill.tick;
        drill.second();
        if (!drill.running().empty()) return;
    }
    FAIL("рывка не было");
}

TEST_CASE("инициативный командир поднимает людей раньше, опытный раньше соображает") {
    const auto waited = [](float initiative, float experience) {
        Drill drill;
        drill.character.initiative = initiative;
        drill.state.experience = experience;
        drill.enemy_at({50, 95, 0});
        return drill.until_bound();
    };
    CHECK(waited(1.0f, 0.5f) < waited(0.0f, 0.5f));
    CHECK(waited(0.5f, 1.0f) < waited(0.5f, 0.0f));
}

TEST_CASE("рывок сорвался: командир не ждёт вечно и меняет группы") {
    Drill drill;
    drill.enemy_at({50, 95, 0});
    drill.until_bound();
    const std::set<std::size_t> first = drill.running();
    for (const std::size_t i : first) drill.orders[i] = {};  // легли и не встают
    for (int s = 0; s <= static_cast<int>(number("bound_s")); ++s) drill.second();
    for (const std::size_t i : first) CHECK(drill.orders[i].kind == OrderKind::Cover);
    drill.until_bound();
    for (const std::size_t i : drill.running()) CHECK_FALSE(first.contains(i));
}

TEST_CASE("рывок кончается у укрытия, если оно рядом с точкой") {
    Drill drill;
    for (int i = 0; i < 8; ++i) {
        const float x = 33.0f + 5.0f * static_cast<float>(i);
        drill.field.put({x - 1, 23, 0}, {x + 1, 23.5f, 1.2f});
    }
    drill.field.build();
    drill.part = make_squad(*drill.field.terrain, *drill.field.navigation, field::body(), numbers());
    drill.enemy_at({50, 95, 0});
    drill.threats = {field::shooter({50, 95, 1})};
    drill.until_bound();
    for (const std::size_t i : drill.running()) {
        const Vec3 place = drill.orders[i].place;
        CHECK(place.y > 20.0f);
        CHECK(place.y < 23.0f);  // без стенки рывок кончился бы на 25
    }
}

TEST_CASE("командует старший из тех, о ком не знают, что он выбыл") {
    Drill drill;
    drill.tick = 20;
    CHECK(drill.ask(1).orders.empty());
    drill.known[0] = std::nullopt;  // пропал из виду
    CHECK(drill.ask(1).orders.empty());
    drill.known[0] = Condition::Dead;
    const CommandResult result = drill.ask(1);
    CHECK(result.orders.size() == 7);  // погибшему не приказывает
    CHECK(drill.ask(2).orders.empty());
}

namespace {

// Боец, который сам не командир: что он думает о командире, помнит только его план.
struct Waiting {
    Drill drill;
    std::size_t who;
    SquadPlan plan;
    CommandVoice voice;
    explicit Waiting(std::size_t w) : who(w) { drill.known.assign(8, std::nullopt); }  // никого не видит

    CommandResult second() {
        drill.tick += Drill::ticks;
        drill.plan = plan;
        drill.voice = voice;
        CommandResult result = drill.ask(who);
        plan = result.plan;
        return result;
    }
    void hears(std::uint32_t speaker) { voice = {FighterId{speaker}, drill.tick + Drill::ticks}; }

    // Сколько секунд прошло до первого приказа, не больше limit.
    int until_commands(int limit) {
        for (int s = 1; s < limit; ++s) {
            if (!second().orders.empty()) return s;
        }
        return limit;
    }
};

int silence() { return static_cast<int>(number("silence_s")); }

}  // namespace

TEST_CASE("командир упал на глазах: следующий командует сразу и говорит почему, один раз") {
    Waiting next(1);
    CHECK_FALSE(next.second().took);
    next.drill.known[0] = Condition::Incapacitated;
    const CommandResult result = next.second();
    REQUIRE(result.took);
    CHECK(result.took->after == FighterId{0});
    CHECK(result.took->why == CommanderLost::SeenFallen);
    CHECK(result.orders.size() == 7);
    CHECK_FALSE(next.second().took);
}

TEST_CASE("командир не сказал ни слова с начала боя: молчание ничего не значит") {
    Waiting next(1);
    CHECK(next.until_commands(5 * silence()) == 5 * silence());
}

TEST_CASE("командир замолчал, и его не видно: следующий ждёт положенный срок") {
    Waiting next(1);
    next.hears(0);
    next.second();
    for (int s = 0; s < silence(); ++s) {
        const CommandResult waiting = next.second();
        CHECK(waiting.orders.empty());
        CHECK_FALSE(waiting.took);
    }
    const CommandResult result = next.second();
    REQUIRE(result.took);
    CHECK(result.took->why == CommanderLost::Silent);
    CHECK_FALSE(result.orders.empty());
}

TEST_CASE("каждый услышанный приказ командира начинает ожидание заново") {
    Waiting next(1);
    for (int s = 0; s < 3 * silence(); ++s) {
        if (s % 10 == 0) next.hears(0);
        CHECK(next.second().orders.empty());
    }
    CHECK(next.until_commands(2 * silence()) > silence() - 10);
}

TEST_CASE("третий по старшинству даёт второму время подать голос, а услышав его, не командует") {
    Waiting third(2);
    third.drill.known[0] = Condition::Dead;
    CHECK(third.until_commands(3 * silence()) == static_cast<int>(number("heir_s")) + 2);

    Waiting patient(2);
    patient.drill.known[0] = Condition::Dead;
    for (int s = 0; s < 3 * silence(); ++s) {
        if (s % 10 == 5) patient.hears(s % 20 == 5 ? 1 : 3);  // младший, заговорив, срок старшего не сокращает
        CHECK(patient.second().orders.empty());
    }
    patient.drill.known[1] = Condition::Dead;
    const CommandResult result = patient.second();
    REQUIRE(result.took);
    CHECK(result.took->after == FighterId{1});
}

TEST_CASE("новый командир услышал старшего: уступает и свой план бросает. Младшему не уступает") {
    Waiting next(1);
    next.drill.enemy_at({50, 95, 0});
    next.hears(0);
    REQUIRE(next.until_commands(2 * silence()) < 2 * silence());
    REQUIRE_FALSE(next.plan.half.empty());
    next.hears(2);
    next.second();
    CHECK_FALSE(next.plan.half.empty());
    next.hears(0);
    CHECK(next.second().orders.empty());
    CHECK(next.plan.half.empty());
    CHECK(next.plan.told.empty());
    CHECK(next.plan.leader == 0);
}

TEST_CASE("о погибшем командире боец забыл: прежним командиром он от этого не становится") {
    Waiting next(1);
    next.drill.known[0] = Condition::Dead;
    next.second();
    next.drill.known[0] = std::nullopt;
    next.drill.tick += Drill::ticks * 10;
    CHECK_FALSE(next.second().orders.empty());
}

TEST_CASE("новый командир начинает с чистого листа: снова оценивает врага и прижимает его") {
    Waiting next(1);
    next.drill.enemy_at({50, 95, 0});
    next.drill.known[0] = Condition::Dead;
    CHECK(next.second().orders.empty());  // ещё соображает
    CHECK(next.plan.phase == SquadPhase::Advance);
    REQUIRE(next.until_commands(20) < 20);
    CHECK(next.plan.phase == SquadPhase::Cover);
}

TEST_CASE("командир молчит: он в оцепенении или задача не «занять»") {
    Drill numb;
    numb.state.fear_stage = FearStage::Apathetic;
    CHECK(numb.ask(0).orders.empty());
    Drill holding;
    holding.squad.task.kind = OrderKind::Hold;
    CHECK(holding.ask(0).orders.empty());
}

TEST_CASE("врага давно не видно: снова идут все вместе") {
    Drill drill;
    drill.enemy_at({50, 95, 0});
    for (int s = 0; s < 5; ++s) drill.second();
    REQUIRE(drill.running().empty());
    drill.enemies.clear();
    drill.character.initiative = 0.0f;
    for (int s = 0; s <= static_cast<int>(number("calm_s")); ++s) {
        drill.second();
        for (const Order& order : drill.orders) {
            if (order.kind == OrderKind::Cover) CHECK(order.place == Vec3{50, 95, 0});
        }
    }
    CHECK(drill.running().size() == 8);
}

TEST_CASE("край поля: рывок не ведёт за карту, а последний ведёт прямо к цели") {
    Drill drill;
    drill.squad.task.place = {3, 97, 0};
    for (std::size_t i = 0; i < drill.places.size(); ++i) drill.places[i] = {1.0f + static_cast<float>(i), 80, 0};
    drill.enemy_at({3, 99, 0});
    for (int s = 0; s < 90; ++s) {
        drill.second();
        for (const OrderGiven& given : drill.said) CHECK(drill.field.terrain->contains(ground(given.order.place)));
    }
}

TEST_CASE("непригодные числа не принимаются") {
    ParameterTable broken = numbers();
    broken.set("bound_m", {-1.0});
    const field::Field& field = field::prototype();
    CHECK_THROWS_AS(make_squad(*field.terrain, *field.navigation, field::body(), broken), std::invalid_argument);
    ParameterTable hasty = numbers();
    hasty.set("silence_s", {number("repeat_s")});  // живого командира сочли бы пропавшим
    CHECK_THROWS_AS(make_squad(*field.terrain, *field.navigation, field::body(), hasty), std::invalid_argument);
}
