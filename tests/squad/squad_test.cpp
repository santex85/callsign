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
        return part->command({{tick, ticks}, {1, 1}, self, character, state, knowledge, squad, plan});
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
}

// Атака с местом отхода и двумя подходами: короткий прямо, длинный стороной.
Drill attack(Character character, float experience) {
    Drill drill;
    drill.squad.rally = Vec3{50, 5, 0};
    drill.squad.enemy_places = {{50, 92, 0}};
    drill.squad.ways = {{{5, 20, 0}, {5, 88, 0}, {45, 90, 0}}, {{50, 50, 0}, {50, 90, 0}}};
    drill.field.put({10, 10, 0}, {10.5f, 92, 3});
    drill.field.build();
    drill.part = make_squad(*drill.field.terrain, *drill.field.navigation, field::body(), numbers());
    drill.character = character;
    drill.state.experience = experience;
    return drill;
}
constexpr Character bold{0.8f, 0.5f, 1.0f, 0.2f, 0.5f, 0.5f}, cautious{0.5f, 0.5f, 0.1f, 0.9f, 0.5f, 0.5f};

TEST_CASE("одни и те же потери: осторожный командир уводит людей, смелый продолжает, и причина названа") {
    const auto after_losses = [](Character character) {
        Drill drill = attack(character, 0.5f);
        drill.known[6] = Condition::Incapacitated;
        for (int s = 0; s < 30; ++s) drill.second();  // не один удар, а двое порознь
        drill.known[7] = Condition::Incapacitated;
        drill.second();
        return drill.plan;
    };
    CHECK_FALSE(after_losses(bold).leaving);
    CHECK_FALSE(after_losses({}).leaving);
    const SquadPlan left = after_losses(cautious);
    CHECK(left.leaving);
    CHECK(left.why.motive == Motive::Cautious);
}

TEST_CASE("новичок знает только прямую дорогу, и причина названа") {
    const auto chosen = [](float experience) {
        Drill drill = attack(cautious, experience);
        for (int s = 0; s < 400 && drill.plan.way < 0; ++s) drill.second();
        return drill.plan;
    };
    CHECK(chosen(0.5f).way == 0);
    const SquadPlan novice = chosen(0.0f);
    CHECK(novice.way == 1);
    CHECK(novice.why.motive == Motive::Novice);
}

// --- Приказы игрока ---

// Оборона, которую ведёт сам командир, и слова игрока к ней.
struct Led {
    Drill drill = attack({}, 0.5f);
    std::vector<StandingAsk> asked{8};
    std::vector<OrderGiven> said;

    void ask(std::size_t who, OrderKind kind, Vec3 place = {}, RiskLimit risk = RiskLimit::Normal) {
        asked[who] = {{drill.squad.members[who], kind, place, risk}, drill.tick};
    }
    void second() {
        drill.tick += Drill::ticks;
        CommandInput in = input();
        CommandResult result = drill.part->command(in);
        drill.plan = std::move(result.plan);
        said = std::move(result.orders);
        for (const OrderGiven& given : said) drill.orders[given.target.value] = given.order;
    }
    const OrderGiven* to(std::size_t who) const {
        const auto found = std::ranges::find(said, drill.squad.members[who], &OrderGiven::target);
        return found == said.end() ? nullptr : &*found;
    }

private:
    Body self_;
    Knowledge knowledge_;
    CommandInput input() {
        self_.id = drill.squad.members[0];
        self_.pose.position = drill.places[0];
        knowledge_.contacts = drill.enemies;
        for (std::size_t i = 1; i < drill.places.size(); ++i) {
            Contact mate;
            mate.subject = drill.squad.members[i];
            mate.side = self_.side;
            mate.last_position = drill.places[i];
            mate.confidence = 1.0f;
            mate.condition = drill.known[i];
            knowledge_.contacts.push_back(mate);
        }
        CommandInput in{{drill.tick, Drill::ticks}, {1, 1}, self_, drill.character, drill.state, knowledge_, drill.squad, drill.plan};
        in.asked = asked;
        return in;
    }
};

TEST_CASE("командир передаёт слова игрока своим голосом, остальными распоряжается сам") {
    Led led;
    led.second();
    led.ask(3, OrderKind::Take, {20, 30, 0}, RiskLimit::AtAnyCost);
    led.second();
    const OrderGiven* given = led.to(3);
    REQUIRE(given);
    CHECK(given->reason == OrderReason::Player);
    CHECK(given->order.kind == OrderKind::Take);
    CHECK(given->order.risk == RiskLimit::AtAnyCost);
    CHECK(length(given->order.place - Vec3{20, 30, 0}) < 10.0f);
    for (const OrderGiven& other : led.said) {
        if (other.target != led.drill.squad.members[3]) CHECK(other.reason != OrderReason::Player);
    }
    // Пока игрок не передумал, командир им не распоряжается, что бы ни задумал.
    for (int s = 0; s < 120; ++s) {
        led.second();
        if (const OrderGiven* again = led.to(3)) CHECK(again->reason == OrderReason::Player);
    }
    led.ask(3, OrderKind::None);
    bool returned = false;
    for (int s = 0; s < 30 && !returned; ++s) {
        led.second();
        returned = led.to(3) && led.to(3)->reason != OrderReason::Player;
    }
    CHECK(returned);
}

TEST_CASE("отойти ведёт к месту сбора, двоих в одну точку не ставит, выбывшему не говорит") {
    Led led;
    for (const std::size_t who : {2, 3}) led.ask(who, OrderKind::Withdraw);
    led.ask(4, OrderKind::Hold, {50, 20, 0});
    led.drill.known[4] = Condition::Incapacitated;
    led.second();
    REQUIRE(led.to(2));
    REQUIRE(led.to(3));
    CHECK(led.to(2)->order.kind == OrderKind::Withdraw);
    CHECK(length(led.to(2)->order.place - *led.drill.squad.rally) < 10.0f);
    CHECK_FALSE(led.to(2)->order.place == led.to(3)->order.place);
    CHECK_FALSE(led.to(4));

    // Дошёл: там и держится, а не бежит к той же точке снова.
    led.drill.places[2] = led.to(2)->order.place;
    bool holds = false;
    for (int s = 0; s < 30 && !holds; ++s) {
        led.second();
        holds = led.to(2) && led.to(2)->order.kind == OrderKind::Hold && led.to(2)->reason == OrderReason::Player;
    }
    CHECK(holds);
}

TEST_CASE("занять вдвоём под взглядом врага: один идёт, другой держит огнём, потом идёт и он") {
    Led led;
    led.drill.enemy_at({50, 60, 0});
    for (const std::size_t who : {2, 3}) led.ask(who, OrderKind::Take, {45, 30, 0}, RiskLimit::SparePeople);
    led.second();
    REQUIRE(led.to(2));
    REQUIRE(led.to(3));
    const std::size_t goes = led.to(2)->order.kind == OrderKind::Take ? 2 : 3, covers = 5 - goes;
    CHECK(led.to(goes)->order.kind == OrderKind::Take);
    CHECK(led.to(covers)->order.kind == OrderKind::Cover);
    CHECK(length(led.to(covers)->order.place - Vec3{50, 60, 0}) < 1.0f);
    CHECK(led.to(covers)->order.risk == RiskLimit::SparePeople);
    CHECK(led.to(covers)->reason == OrderReason::Player);
    for (int s = 0; s < 20; ++s) {
        led.second();
        CHECK_FALSE((led.to(covers) && led.to(covers)->order.kind == OrderKind::Take));  // первый ещё не дошёл
    }
    led.drill.places[goes] = led.drill.orders[goes].place;
    bool followed = false;
    for (int s = 0; s < 5 && !followed; ++s) {
        led.second();
        followed = led.to(covers) && led.to(covers)->order.kind == OrderKind::Take;
    }
    CHECK(followed);
}

TEST_CASE("занять вдвоём, когда врага не видно: идут оба, каждый на своё место") {
    Led led;
    for (const std::size_t who : {2, 3}) led.ask(who, OrderKind::Take, {45, 30, 0});
    led.second();
    REQUIRE(led.to(2));
    REQUIRE(led.to(3));
    CHECK(led.to(2)->order.kind == OrderKind::Take);
    CHECK(led.to(3)->order.kind == OrderKind::Take);
    CHECK_FALSE(led.to(2)->order.place == led.to(3)->order.place);
}

TEST_CASE("к раненому втроём: идёт один, остальные прикрывают, а упал он, идёт следующий") {
    Led led;
    led.drill.squad.task.kind = OrderKind::Hold;
    led.drill.known[7] = Condition::Incapacitated;
    led.drill.enemy_at({64, 50, 0});
    for (const std::size_t who : {2, 3, 4}) led.ask(who, OrderKind::Rescue, led.drill.places[7]);
    led.second();
    const auto sent = [&] {
        std::vector<std::size_t> who;
        for (const std::size_t i : {2, 3, 4}) {
            if (led.drill.orders[i].kind == OrderKind::Rescue) who.push_back(i);
        }
        return who;
    };
    REQUIRE(sent().size() == 1);
    const std::size_t first = sent().front();
    for (const std::size_t i : {2, 3, 4}) CHECK((i == first || led.drill.orders[i].kind == OrderKind::Cover));
    led.drill.known[first] = Condition::Dead;
    led.second();
    CHECK(sent().size() == 2);  // прежний и один новый

    // Врага не видно: второй там не нужен, им снова распоряжается командир.
    Led quiet;
    quiet.drill.squad.task.kind = OrderKind::Hold;
    quiet.drill.known[7] = Condition::Incapacitated;
    for (const std::size_t who : {2, 3}) quiet.ask(who, OrderKind::Rescue, quiet.drill.places[7]);
    quiet.second();
    CHECK((quiet.to(2) && quiet.to(2)->reason == OrderReason::Player) != (quiet.to(3) && quiet.to(3)->reason == OrderReason::Player));
}

TEST_CASE("прикрыть вдвоём: каждому свой враг, а откуда не достать, туда не стреляет, а меняет место") {
    Led led;
    led.drill.enemy_at({45, 60, 0});
    led.drill.enemies.push_back(led.drill.enemies.front());
    led.drill.enemies.back().subject = FighterId{101};
    led.drill.enemies.back().last_position = {56, 60, 0};
    for (const std::size_t who : {2, 5}) led.ask(who, OrderKind::Cover, {50, 60, 0});
    led.second();
    REQUIRE(led.to(2));
    REQUIRE(led.to(5));
    CHECK(led.to(2)->order.kind == OrderKind::Cover);
    CHECK(led.to(5)->order.kind == OrderKind::Cover);
    CHECK_FALSE(led.to(2)->order.place == led.to(5)->order.place);

    Led blind;
    blind.drill.field.put({60, 16, 0}, {68, 16.5f, 3});       // стена прямо перед бойцом
    blind.drill.field.put({69, 11, 0}, {76, 11.3f, 0.5f});  // а за низкой рядом можно лечь
    blind.drill.field.build();
    blind.drill.part = make_squad(*blind.drill.field.terrain, *blind.drill.field.navigation, field::body(), numbers());
    blind.ask(7, OrderKind::Cover, {64, 60, 0});
    blind.second();
    REQUIRE(blind.to(7));
    REQUIRE(blind.to(7)->order.kind == OrderKind::Take);
    blind.drill.places[7] = blind.to(7)->order.place;
    bool covers = false;
    for (int s = 0; s < 5 && !covers; ++s) {
        blind.second();
        covers = blind.to(7) && blind.to(7)->order.kind == OrderKind::Cover;
    }
    CHECK(covers);
}
