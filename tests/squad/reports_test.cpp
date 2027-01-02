#include <algorithm>

#include "../navigation/field.hpp"
#include "callsign/contracts/formulas.hpp"
#include "callsign/squad/squad.hpp"

using namespace callsign;

namespace {

const ParameterTable& numbers() {
    static const ParameterTable table = make_data()->load_parameters(std::filesystem::path(CALLSIGN_DATA_DIR) / "squad/numbers.toml");
    return table;
}
float number(const char* name) { return static_cast<float>(numbers().at(name).value); }

// Боец 1 в отделении из трёх, командир 0 стоит в 10 м. Раз в секунду бойца спрашивают, что он скажет.
struct Talker {
    static constexpr int ticks = 20;
    field::Field field = field::flat();
    std::unique_ptr<SquadPart> part;
    SquadSpec squad{{{0}, {1}, {2}}, {OrderKind::Hold, {50, 50, 0}, 5.0f, RiskLimit::Normal}};
    Body self;
    Character character;
    FighterState state;
    Knowledge known;
    SquadPlan plan;
    Tick tick = 0;

    Talker() {
        field.build();
        part = make_squad(*field.terrain, *field.navigation, field::body(), numbers());
        self.id = {1};
        self.pose.position = {50, 10, 0};
        self.loadout.rounds_loaded = 30;
        self.loadout.rounds_spare = 90;
        Contact commander;
        commander.subject = FighterId{0};
        commander.side = Side::Ours;
        commander.last_position = {40, 10, 0};
        commander.confidence = 1.0f;
        known.contacts.push_back(commander);
    }
    Contact& commander() { return known.contacts[0]; }
    Contact& sees(std::uint32_t id, Vec3 place, float error = 3.0f) {
        Contact enemy;
        enemy.id = id;
        enemy.subject = FighterId{id};
        enemy.side = Side::Theirs;
        enemy.last_position = place;
        enemy.position_error_m = error;
        enemy.confidence = 0.9f;
        enemy.last_noticed = tick + ticks;
        known.contacts.push_back(enemy);
        return known.contacts.back();
    }
    // Врагов боец видит всё время, пока не сказано иначе.
    std::vector<ReportGiven> second(bool still_sees = true) {
        tick += ticks;
        for (Contact& c : known.contacts) {
            if (still_sees && c.side == Side::Theirs) c.last_noticed = tick;
        }
        CommandResult result = part->command({{tick, ticks}, {1, 1}, self, character, state, known, squad, plan});
        plan = std::move(result.plan);
        CHECK(result.orders.empty());
        CHECK(result.reports.size() <= 1);  // за раз говорит одно
        return result.reports;
    }
    std::vector<std::pair<int, ReportGiven>> listen(int seconds) {
        std::vector<std::pair<int, ReportGiven>> said;
        for (int s = 0; s < seconds; ++s) {
            for (const ReportGiven& given : second()) said.emplace_back(s, given);
        }
        return said;
    }
};

}  // namespace

TEST_CASE("увидел врага: докладывает командиру не сразу, один раз и со своей ошибкой") {
    Talker talker;
    talker.sees(7, {60, 80, 0}, 4.5f);
    const auto said = talker.listen(20);
    REQUIRE(said.size() == 1);
    CHECK(static_cast<float>(said[0].first) >= number("say_s"));
    CHECK(static_cast<float>(said[0].first) <= number("say_s") + 1.0f);
    const ReportGiven& given = said[0].second;
    CHECK(given.kind == ReportKind::Enemy);
    CHECK(given.target == FighterId{0});
    CHECK(given.speaker == FighterId{1});
    CHECK(given.place == Vec3{60, 80, 0});
    CHECK(given.place_error_m == 4.5f);
    CHECK(given.confidence == 0.9f);
    CHECK_FALSE(given.moved_from);
    CHECK(given.from == talker.self.pose.position);
    CHECK(given.audible_radius_m == number("voice_m"));
}

TEST_CASE("враг перебежал: боец называет новое место и напоминает прежнее") {
    Talker talker;
    talker.sees(7, {60, 80, 0});
    REQUIRE(talker.listen(10).size() == 1);
    talker.known.contacts[1].last_position = {60, 80 - number("report_moved_m") + 1.0f, 0};
    CHECK(talker.listen(10).empty());
    talker.known.contacts[1].last_position = {60, 80 - number("report_moved_m"), 0};
    const auto said = talker.listen(10);
    REQUIRE(said.size() == 1);
    CHECK(said[0].second.place == talker.known.contacts[1].last_position);
    CHECK(said[0].second.moved_from == Vec3{60, 80, 0});
}

TEST_CASE("докладывает только о враге, которого видел сам и недавно") {
    const auto silent = [](auto change) {
        Talker talker;
        change(talker.sees(7, {60, 80, 0}));
        return talker.listen(10).empty();
    };
    CHECK_FALSE(silent([](Contact&) {}));
    CHECK_FALSE(silent([](Contact& c) { c.condition.reset(); }));
    CHECK(silent([](Contact& c) { c.subject.reset(); }));  // услышал или узнал со слов
    CHECK(silent([](Contact& c) { c.side.reset(); }));
    CHECK(silent([](Contact& c) { c.side = Side::Ours; }));
    CHECK(silent([](Contact& c) { c.condition = Condition::Dead; }));

    Talker late;
    late.commander().last_position = {40, 200, 0};  // рядом никого, сказать некому
    late.sees(7, {60, 80, 0});
    for (int s = 0; s < 10; ++s) CHECK(late.second().empty());
    late.commander().last_position = {40, 10, 0};
    for (int s = 0; s < 10; ++s) late.tick += Talker::ticks;  // командир вернулся, а врага давно не видно
    CHECK(late.second(false).empty());
}

TEST_CASE("командир далеко: боец не кричит впустую, а доложит, когда тот окажется рядом") {
    Talker talker;
    talker.commander().last_position = {50, 10 + number("voice_m") + 1.0f, 0};
    talker.sees(7, {60, 80, 0});
    CHECK(talker.listen(10).empty());
    talker.commander().last_position = {50, 10 + number("voice_m"), 0};
    CHECK(talker.listen(1).size() == 1);
    Talker lost;
    lost.sees(7, {60, 80, 0});
    lost.known.contacts.erase(lost.known.contacts.begin());  // не помнит, где командир
    CHECK(lost.listen(10).empty());
}

TEST_CASE("ранен и мало патронов: говорит по разу, враг важнее, через минуту повторяет") {
    Talker talker;
    talker.second();  // с этим запасом он начал бой
    talker.state.wounds.push_back({BodyRegion::Arm, 0.3f, 0.2f});
    talker.self.loadout.rounds_loaded = 20;
    talker.self.loadout.rounds_spare = 0;
    talker.sees(7, {60, 80, 0});
    auto said = talker.listen(20);
    REQUIRE(said.size() == 3);
    CHECK(said[0].second.kind == ReportKind::Enemy);
    CHECK(said[1].second.kind == ReportKind::Wounded);
    CHECK(said[2].second.kind == ReportKind::LowAmmo);
    CHECK(said[1].second.from == talker.self.pose.position);

    talker.state.wounds.push_back({BodyRegion::Leg, 0.3f, 0.2f});
    said = talker.listen(10);
    REQUIRE(said.size() == 1);
    CHECK(said[0].second.kind == ReportKind::Wounded);

    talker.self.loadout.rounds_spare = 90;  // пополнил
    said = talker.listen(static_cast<int>(number("report_again_s")));
    CHECK(std::ranges::none_of(said, [](const auto& each) { return each.second.kind == ReportKind::LowAmmo; }));
    CHECK(std::ranges::count_if(said, [](const auto& each) { return each.second.kind == ReportKind::Wounded; }) == 1);
}

TEST_CASE("опытный докладывает раньше новичка, в оцепенении молчат") {
    const auto waited = [](float experience) {
        Talker talker;
        talker.state.experience = experience;
        talker.sees(7, {60, 80, 0});
        const auto said = talker.listen(10);
        REQUIRE(said.size() == 1);
        return said[0].first;
    };
    CHECK(waited(1.0f) < waited(0.0f));
    Talker frozen;
    frozen.state.fear_stage = FearStage::Apathetic;
    frozen.sees(7, {60, 80, 0});
    CHECK(frozen.listen(10).empty());
}

TEST_CASE("командир погиб: докладывают следующему по старшинству, а он сам не докладывает никому") {
    Talker talker;
    talker.self.id = {2};
    Contact next = talker.commander();
    next.subject = FighterId{1};
    talker.known.contacts.push_back(next);
    talker.commander().condition = Condition::Dead;
    talker.sees(7, {60, 80, 0});
    const auto said = talker.listen(10);
    REQUIRE(said.size() == 1);
    CHECK(said[0].second.target == FighterId{1});

    Talker heir;
    heir.commander().condition = Condition::Dead;
    heir.sees(7, {60, 80, 0});
    CHECK(heir.listen(10).empty());
}

TEST_CASE("враг упал и больше не шевелится: бойцы не докладывают о нём снова и снова, пока он не оживёт") {
    Talker talker;
    talker.sees(7, {60, 80, 0});
    REQUIRE(talker.listen(10).size() == 1);
    talker.known.contacts[1].still_since = talker.tick;
    const int minutes = static_cast<int>(3.0f * number("report_again_s"));
    CHECK(talker.listen(minutes).empty());
    talker.known.contacts[1].still_since.reset();
    CHECK(talker.listen(10).size() == 1);
}
