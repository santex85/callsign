#include "callsign/journal/journal.hpp"

#include <cmath>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <limits>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "../loop/lively_parts.hpp"
#include "../support/temp_folder.hpp"
#include "callsign/contracts/digest.hpp"
#include "callsign/loop/battle.hpp"
#include "doctest/doctest.h"

using namespace callsign;

namespace {

// Файл в собственной временной папке, которая убирается за собой.
struct TempFile {
    explicit TempFile(const std::string& name) : path(folder.path / name) {}

    std::string bytes() const {
        std::ifstream in(path, std::ios::binary);
        return {std::istreambuf_iterator<char>(in), {}};
    }
    void replace(const std::string& bytes) const {
        std::ofstream(path, std::ios::binary | std::ios::trunc) << bytes;
    }

    support::TempFolder folder;
    std::filesystem::path path;
};

// Отпечаток кадра. Подходит и для того, что отдал цикл, и для прочитанного из файла.
template <class AnyFrame>
std::uint64_t digest(const AnyFrame& frame) {
    Digest d;
    d.all(frame.clock.tick, frame.clock.ticks_per_second);
    const auto list = [&d](const auto& items) {
        d.bits(items.size());
        for (const auto& item : items) d.all(item);
    };
    list(frame.bodies);
    list(frame.minds);
    list(frame.projectiles);
    list(frame.events);
    list(frame.decisions);
    return d.value();
}

// Пишет бой в файл и одновременно запоминает отпечаток каждого кадра прямо из цикла.
struct WitnessedJournal final : Journal {
    WitnessedJournal(const std::filesystem::path& file, std::vector<std::uint64_t>& seen_)
        : inner(make_journal(file)), seen(seen_) {}
    void begin(const BattleSetup& setup, const Catalog& catalog) override { inner->begin(setup, catalog); }
    void record(const Frame& frame) override {
        seen.push_back(digest(frame));
        inner->record(frame);
    }
    void finish() override { inner->finish(); }

    std::unique_ptr<Journal> inner;
    std::vector<std::uint64_t>& seen;
};

// Бой учебных частей: бегут, стреляют, получают раны, помнят и забывают.
std::vector<std::uint64_t> record_battle(const std::filesystem::path& file, double seconds, unsigned threads = 1) {
    std::vector<std::uint64_t> seen;
    Parts parts = lively::make_parts();
    parts.journal = std::make_unique<WitnessedJournal>(file, seen);
    LoopSettings settings;
    settings.threads = threads;
    Battle battle(lively::make_setup(16, 7), std::move(parts), lively::make_catalog(), settings);
    battle.run_seconds(seconds);
    battle.finish();
    return seen;
}

// Бой из одного бойца, кадры которого проверка складывает сама.
struct OneFighter {
    std::vector<Body> bodies{Body{FighterId{0}}};
    std::vector<Mind> minds{Mind{}};
    std::vector<Projectile> projectiles;
    std::vector<Event> events;
    std::vector<DecisionRecord> decisions;

    static BattleSetup setup() {
        BattleSetup setup;
        setup.fighters.emplace_back();
        return setup;
    }
    Frame frame(Tick tick) const { return {Clock{tick, 20}, bodies, minds, projectiles, events, decisions}; }
};

Decision decision(std::string why, std::vector<RejectedOption> rejected) {
    Decision result;
    result.reason.text = std::move(why);
    result.rejected = std::move(rejected);
    return result;
}

}  // namespace

TEST_CASE("запись: бой восстанавливается шаг за шагом, в любом порядке") {
    const TempFile file("battle");
    const auto seen = record_battle(file.path, 30.0);
    REQUIRE(seen.size() == 601);

    const auto record = open_record(file.path);
    CHECK(record->state() == RecordState::Complete);
    REQUIRE(record->frame_count() == seen.size());

    // Бой должен быть содержательным, иначе проверка ничего не доказывает.
    std::size_t events = 0, decisions = 0, projectiles = 0, wounds = 0, contacts = 0;
    bool same = true;
    for (std::size_t i = 0; i < seen.size(); ++i) {
        const RecordedFrame frame = record->read(i);
        same = same && frame.clock.tick == static_cast<Tick>(i) && digest(frame) == seen[i];
        events += frame.events.size();
        decisions += frame.decisions.size();
        projectiles += frame.projectiles.size();
        for (const Mind& mind : frame.minds) {
            wounds += mind.state.wounds.size();
            contacts += mind.knowledge.contacts.size();
        }
    }
    CHECK(same);
    CHECK(events > 0);
    CHECK(decisions > 0);
    CHECK(projectiles > 0);
    CHECK(wounds > 0);
    CHECK(contacts > 0);

    SUBCASE("назад") {
        for (std::size_t i = seen.size(); i-- > 0;) same = same && digest(record->read(i)) == seen[i];
        CHECK(same);
    }
    SUBCASE("вразброс и дважды один кадр") {
        Random random(1, 1);
        for (int i = 0; i < 300; ++i) {
            const std::size_t at = random.next() % seen.size();
            same = same && digest(record->read(at)) == seen[at] && digest(record->read(at)) == seen[at];
        }
        CHECK(same);
    }
    CHECK_THROWS_AS(record->read(seen.size()), std::out_of_range);
}

TEST_CASE("запись: одинаковый бой даёт одинаковый файл, и от числа потоков он не зависит") {
    const TempFile one("one");
    const TempFile again("again");
    const TempFile four("four");
    record_battle(one.path, 10.0);
    record_battle(again.path, 10.0);
    record_battle(four.path, 10.0, 4);
    CHECK(one.bytes() == again.bytes());
    CHECK(one.bytes() == four.bytes());
}

TEST_CASE("запись: начальная обстановка и каталог") {
    BattleSetup setup;
    setup.seed = 0xfedcba9876543210ULL;
    setup.map = make_flat_map(30.0f, 20.0f);
    setup.map.tiles[1].heights[7] = -1.1f;
    setup.map.obstacles.push_back({{1, 2, 3}, {4, 5, 6}, Material::Foliage});
    setup.environment.light = 0.25f;
    FighterSpec fighter;
    fighter.name = "Лис";
    fighter.side = Side::Theirs;
    fighter.pose = {{1.5f, 2.5f, -0.5f}, 3.0f, Stance::Prone, true};
    fighter.loadout = {WeaponId{1}, 30, 90, WeaponId{}, 2, 3};
    fighter.character.care = 0.9f;
    fighter.state.wounds.push_back({BodyRegion::Arm, 0.3f, 0.2f});
    fighter.order = {OrderKind::Hold, {7, 8, 9}, 5.0f, RiskLimit::AtAnyCost};
    Threat threat;
    threat.source = Vec3{10, 11, 12};
    threat.saved_by = {Protection::Trench, Protection::Smoke};
    fighter.knowledge.threats.push_back(threat);
    setup.fighters.push_back(fighter);
    setup.scripted_launches.push_back({40, {std::nullopt, WeaponId{1}, {1, 1, 1}, {2, 2, 2}, 0.1f}});

    setup.scripted_flares.push_back({60, FlareTypeId{0}, {50, 50, 300}});

    Catalog catalog;
    catalog.flares.emplace_back();
    catalog.flares[0].name = "осветительная";
    catalog.flares[0].numbers.set("burn_time_s", {30.0, 20.0, 40.0, Provenance::Provisional, "проверка"});
    catalog.weapons.resize(2);
    catalog.weapons[1].name = "миномёт";
    catalog.weapons[1].kind = WeaponKind::Mortar;
    catalog.weapons[1].numbers.set("скорость", {0.1, 0.05, 0.2, Provenance::Source, "ссылка"});
    catalog.body.set(Stance::Crouching, true, {1.0f, 0.9f, 1.2f, 0.3f, 0.4f});
    catalog.threats.push_back({"подлёт", {Protection::Overhead}, CanRespond::Rarely, {}});

    const TempFile file("setup");
    const auto journal = make_journal(file.path);
    journal->begin(setup, catalog);
    journal->finish();

    const auto record = open_record(file.path);
    CHECK(record->state() == RecordState::Complete);
    CHECK(record->frame_count() == 0);
    const BattleSetup& read = record->setup();
    CHECK(read.seed == setup.seed);
    CHECK(read.map.tiles_x == 2);
    CHECK(read.map.tiles_y == 1);
    REQUIRE(read.map.tiles.size() == 2);
    CHECK(read.map.tiles[1].x == 1);
    CHECK(read.map.tiles[1].heights == setup.map.tiles[1].heights);
    REQUIRE(read.map.obstacles.size() == 1);
    CHECK(read.map.obstacles[0].max == Vec3{4, 5, 6});
    CHECK(read.map.obstacles[0].material == Material::Foliage);
    CHECK(read.environment.light == 0.25f);
    REQUIRE(read.fighters.size() == 1);
    const FighterSpec& f = read.fighters[0];
    CHECK(f.name == "Лис");
    CHECK(f.side == Side::Theirs);
    CHECK(f.pose.position == fighter.pose.position);
    CHECK(f.pose.stance == Stance::Prone);
    CHECK(f.pose.exposed);
    CHECK(f.loadout.rounds_spare == 90);
    CHECK(f.loadout.grenade == WeaponId{});
    CHECK(f.character.care == 0.9f);
    REQUIRE(f.state.wounds.size() == 1);
    CHECK(f.state.wounds[0].region == BodyRegion::Arm);
    CHECK(f.order.kind == OrderKind::Hold);
    CHECK(f.order.risk == RiskLimit::AtAnyCost);
    REQUIRE(f.knowledge.threats.size() == 1);
    CHECK(f.knowledge.threats[0].source == Vec3{10, 11, 12});
    CHECK_FALSE(f.knowledge.threats[0].time_to_react_s);
    CHECK(f.knowledge.threats[0].saved_by == threat.saved_by);
    REQUIRE(read.scripted_launches.size() == 1);
    CHECK(read.scripted_launches[0].tick == 40);
    CHECK_FALSE(read.scripted_launches[0].launch.shooter);

    REQUIRE(record->catalog().weapons.size() == 2);
    const WeaponType& mortar = record->catalog().weapons[1];
    CHECK(mortar.name == "миномёт");
    CHECK(mortar.kind == WeaponKind::Mortar);
    CHECK(mortar.numbers.at("скорость").value == 0.1);
    CHECK(mortar.numbers.at("скорость").provenance == Provenance::Source);
    CHECK(mortar.numbers.at("скорость").note == "ссылка");
    REQUIRE(record->catalog().threats.size() == 1);
    CHECK(record->catalog().threats[0].saved_by == std::vector{Protection::Overhead});
    CHECK(record->catalog().threats[0].can_respond == CanRespond::Rarely);
    REQUIRE(read.scripted_flares.size() == 1);
    CHECK(read.scripted_flares[0].tick == 60);
    CHECK(read.scripted_flares[0].type == FlareTypeId{0});
    CHECK(read.scripted_flares[0].position == Vec3{50, 50, 300});
    REQUIRE(record->catalog().flares.size() == 1);
    CHECK(record->catalog().flares[0].name == "осветительная");
    CHECK(record->catalog().flares[0].numbers.at("burn_time_s").value == 30.0);
    const BodyShapes& body = record->catalog().body;
    REQUIRE(body.contains(Stance::Crouching, true));
    CHECK(body.at(Stance::Crouching, true).eye_m == 1.0f);
    CHECK(body.at(Stance::Crouching, true).half_length_m == 0.4f);
    CHECK_FALSE(body.contains(Stance::Crouching, false));
    CHECK_FALSE(body.contains(Stance::Prone, true));
}

TEST_CASE("запись: дымка и то, что боец понял о состоянии человека") {
    BattleSetup setup;
    setup.map = make_flat_map(10.0f, 10.0f);
    setup.environment.haze_visibility_m = 80.0f;
    FighterSpec fighter;
    for (const std::optional<Condition> each : {std::optional<Condition>{}, std::optional{Condition::Active}, std::optional{Condition::Dead}}) {
        fighter.knowledge.contacts.emplace_back();
        fighter.knowledge.contacts.back().condition = each;
    }
    setup.fighters.push_back(fighter);

    const TempFile file("haze");
    const auto journal = make_journal(file.path);
    journal->begin(setup, {});
    journal->finish();

    const auto record = open_record(file.path);
    CHECK(record->setup().environment.haze_visibility_m == 80.0f);
    REQUIRE(record->setup().fighters.size() == 1);
    const auto& contacts = record->setup().fighters[0].knowledge.contacts;
    REQUIRE(contacts.size() == 3);
    CHECK_FALSE(contacts[0].condition.has_value());
    CHECK(contacts[1].condition == Condition::Active);
    CHECK(contacts[2].condition == Condition::Dead);
}

TEST_CASE("запись: отделения и приказ голосом читаются как были") {
    BattleSetup setup = OneFighter::setup();
    setup.squads.push_back({{FighterId{0}}, {OrderKind::Take, {7, 8, 9}, 5.0f, RiskLimit::AtAnyCost}});
    OneFighter world;
    world.events.push_back({FighterId{0}, OrderGiven{FighterId{0}, {OrderKind::Withdraw, {1, 2, 3}, 4.0f}, {5, 6, 7}, 50.0f}});
    const TempFile file("order");
    const auto journal = make_journal(file.path);
    journal->begin(setup, lively::make_catalog());
    journal->record(world.frame(0));
    journal->finish();

    const auto record = open_record(file.path);
    REQUIRE(record->setup().squads.size() == 1);
    CHECK(record->setup().squads[0].members == std::vector{FighterId{0}});
    CHECK(record->setup().squads[0].task.place == Vec3{7, 8, 9});
    CHECK(digest(record->read(0)) == digest(world.frame(0)));
}

TEST_CASE("запись: решение, причина, доводы и отвергнутые варианты читаются как были") {
    OneFighter one;
    const TempFile file("decision");
    const auto journal = make_journal(file.path);
    journal->begin(OneFighter::setup(), {});
    journal->record(one.frame(0));

    Decision chosen = decision("прижат, жду", {{{ActionKind::MoveTo, {5, 6, 0}, Stance::Standing},
                                                -0.5f,
                                                {"открытое место", {{Argument::Threat, -0.8f}, {Argument::Order, 0.3f}}}}});
    chosen.action = {ActionKind::ChangeStance, {1, 2, 3}, Stance::Prone};
    chosen.score = 0.75f;
    chosen.reason.arguments.push_back({Argument::Cover, 0.6f});
    one.decisions = {{FighterId{0}, chosen}};
    one.minds[0].reason = chosen.reason;
    one.minds[0].decided_at = 1;
    one.events = {{std::nullopt, Explosion{WeaponId{3}, {9, 9, 0}}}, {FighterId{0}, SelfAid{FighterId{0}, 2, 0.5f}},
                  {std::nullopt, FlareLit{FlareTypeId{1}, {5, 5, 200}}}};
    // Необычные дробные числа не должны превращаться в обычные.
    one.bodies[0].velocity = {-0.0f, std::numeric_limits<float>::denorm_min(), 0.1f};
    one.minds[0].state.stress = std::numeric_limits<float>::quiet_NaN();
    journal->record(one.frame(1));
    one.decisions.clear();
    one.events.clear();
    journal->record(one.frame(2));
    journal->finish();

    const auto record = open_record(file.path);
    REQUIRE(record->frame_count() == 3);
    CHECK(record->read(0).decisions.empty());
    const RecordedFrame frame = record->read(1);
    REQUIRE(frame.decisions.size() == 1);
    const Decision& read = frame.decisions[0].decision;
    CHECK(frame.decisions[0].fighter == FighterId{0});
    CHECK(read.action.kind == ActionKind::ChangeStance);
    CHECK(read.score == 0.75f);
    CHECK(read.reason.text == "прижат, жду");
    REQUIRE(read.reason.arguments.size() == 1);
    CHECK(read.reason.arguments[0].argument == Argument::Cover);
    REQUIRE(read.rejected.size() == 1);
    CHECK(read.rejected[0].action.kind == ActionKind::MoveTo);
    CHECK(read.rejected[0].action.target == Vec3{5, 6, 0});
    CHECK(read.rejected[0].score == -0.5f);
    CHECK(read.rejected[0].reason.text == "открытое место");
    REQUIRE(read.rejected[0].reason.arguments.size() == 2);
    CHECK(read.rejected[0].reason.arguments[1].argument == Argument::Order);
    CHECK(read.rejected[0].reason.arguments[1].weight == 0.3f);

    REQUIRE(frame.events.size() == 3);
    CHECK_FALSE(frame.events[0].cause);
    CHECK(std::get<Explosion>(frame.events[0].body).position == Vec3{9, 9, 0});
    CHECK(std::get<SelfAid>(frame.events[1].body).wound_index == 2);
    CHECK(std::get<FlareLit>(frame.events[2].body).type == FlareTypeId{1});
    CHECK(std::get<FlareLit>(frame.events[2].body).position == Vec3{5, 5, 200});
    CHECK(std::signbit(frame.bodies[0].velocity.x));
    CHECK(frame.bodies[0].velocity.y == std::numeric_limits<float>::denorm_min());
    CHECK(std::isnan(frame.minds[0].state.stress));

    // Причина видна и на тех шагах, где нового решения не было.
    const RecordedFrame later = record->read(2);
    CHECK(later.decisions.empty());
    CHECK(later.events.empty());
    CHECK(later.minds[0].reason.text == "прижат, жду");
    CHECK(later.minds[0].decided_at == 1);
}

TEST_CASE("запись: находит решения без причины или без отвергнутых вариантов") {
    OneFighter one;
    const RejectedOption other{{}, 0.0f, {"опасно", {}}};
    const TempFile file("unexplained");
    const auto journal = make_journal(file.path);
    journal->begin(OneFighter::setup(), {});
    const std::vector<Decision> decisions{decision("жду", {other}), decision("", {other}), decision("жду", {}),
                                          decision("жду", {other, {}})};
    for (std::size_t i = 0; i < decisions.size(); ++i) {
        one.decisions = {{FighterId{0}, decisions[i]}};
        journal->record(one.frame(static_cast<Tick>(i)));
    }
    journal->finish();

    const auto record = open_record(file.path);
    const auto found = unexplained_decisions(*record);
    REQUIRE(found.size() == 3);
    CHECK((found[0].tick == 1 && found[0].no_reason && !found[0].no_rejected));
    CHECK((found[1].tick == 2 && !found[1].no_reason && found[1].no_rejected));
    CHECK((found[2].tick == 3 && found[2].no_reason && !found[2].no_rejected));

    // По оборванной записи ответа нет, а не «всё объяснено».
    const std::string whole = file.bytes();
    file.replace(whole.substr(0, whole.size() - 1));
    const auto torn = open_record(file.path);
    REQUIRE(torn->state() == RecordState::Torn);
    CHECK_THROWS_AS(unexplained_decisions(*torn), std::runtime_error);
}

TEST_CASE("запись: у каждого решения учебного боя есть причина и отвергнутые варианты") {
    const TempFile file("explained");
    record_battle(file.path, 10.0);
    CHECK(unexplained_decisions(*open_record(file.path)).empty());
}

TEST_CASE("запись: бой оборвался, записанное до обрыва читается") {
    const TempFile file("torn");
    SUBCASE("журнал не успели закрыть") {
        std::vector<std::uint64_t> seen;
        Parts parts = lively::make_parts();
        parts.journal = std::make_unique<WitnessedJournal>(file.path, seen);
        Battle battle(lively::make_setup(16, 7), std::move(parts), lively::make_catalog(), {});
        battle.run_seconds(1.0);
        // Файл читается, пока бой ещё идёт: шаги не ждут своей очереди в памяти.
        const auto record = open_record(file.path);
        CHECK(record->state() == RecordState::Torn);
        REQUIRE(record->frame_count() == seen.size());
        CHECK(digest(record->read(20)) == seen[20]);
    }
    SUBCASE("файл обрезан в любом месте") {
        const auto seen = record_battle(file.path, 1.0);
        const std::string whole = file.bytes();
        std::size_t last_count = 0;
        for (std::size_t size = 0; size < whole.size(); size += 97) {
            file.replace(whole.substr(0, size));
            std::unique_ptr<BattleRecord> record;
            try {
                record = open_record(file.path);
            } catch (const std::runtime_error&) {
                CHECK(last_count == 0);  // обрезано само начало
                continue;
            }
            CHECK(record->state() == RecordState::Torn);
            REQUIRE(record->frame_count() >= last_count);
            last_count = record->frame_count();
            if (last_count > 0) REQUIRE(digest(record->read(last_count - 1)) == seen[last_count - 1]);
        }
        // Все шаги на месте, не хватает одного байта в конце.
        file.replace(whole.substr(0, whole.size() - 1));
        const auto record = open_record(file.path);
        CHECK(record->state() == RecordState::Torn);
        CHECK(record->frame_count() == seen.size());
    }
}

TEST_CASE("запись: порча файла видна, а не выдаётся за бой") {
    const TempFile file("damaged");
    const auto seen = record_battle(file.path, 7.5);
    const std::string whole = file.bytes();
    Random random(3, 3);
    int noticed = 0;
    for (int attempt = 0; attempt < 30; ++attempt) {
        std::string damaged = whole;
        char& byte = damaged[random.next() % damaged.size()];
        byte = static_cast<char>(byte ^ static_cast<char>(1u << (random.next() % 8)));
        file.replace(damaged);
        bool trouble = false;
        try {
            const auto record = open_record(file.path);
            trouble = record->state() != RecordState::Complete;
            for (std::size_t i = 0; i < record->frame_count(); ++i) {
                try {
                    const RecordedFrame frame = record->read(i);
                    CHECK(digest(frame) == seen[i]);
                } catch (const std::runtime_error&) {
                    trouble = true;
                }
            }
            // Следующая сотня шагов от порчи не страдает.
            if (record->frame_count() == seen.size() && trouble) {
                int unreadable = 0;
                for (std::size_t i = 0; i < seen.size(); i += 100) {
                    try {
                        record->read(i + 40 < seen.size() ? i + 40 : i);
                    } catch (const std::runtime_error&) {
                        ++unreadable;
                    }
                }
                CHECK(unreadable <= 1);
            }
        } catch (const std::runtime_error&) {
            trouble = true;
        }
        noticed += trouble ? 1 : 0;
    }
    CHECK(noticed == 30);
}

TEST_CASE("запись: пропавший, повторённый и испорченный шаг") {
    // Размеры файла после каждого шага показывают, где в нём какой шаг лежит.
    struct Sizes final : Journal {
        Sizes(const std::filesystem::path& file, std::vector<std::size_t>& after_)
            : path(file), inner(make_journal(file)), after(after_) {}
        void begin(const BattleSetup& setup, const Catalog& catalog) override {
            inner->begin(setup, catalog);
            note();
        }
        void record(const Frame& frame) override {
            inner->record(frame);
            note();
        }
        void finish() override { inner->finish(); }
        void note() { after.push_back(static_cast<std::size_t>(std::filesystem::file_size(path))); }
        std::filesystem::path path;
        std::unique_ptr<Journal> inner;
        std::vector<std::size_t>& after;
    };
    const TempFile file("steps");
    std::vector<std::size_t> after;  // шаг N занимает байты от after[N] до after[N + 1]
    Parts parts = lively::make_parts();
    parts.journal = std::make_unique<Sizes>(file.path, after);
    Battle battle(lively::make_setup(4, 7), std::move(parts), lively::make_catalog(), {});
    battle.run_seconds(2.0);
    battle.finish();
    const std::string whole = file.bytes();
    REQUIRE(after.size() == 42);
    REQUIRE(after.back() < whole.size());
    std::vector<std::uint64_t> seen;
    {
        const auto record = open_record(file.path);
        REQUIRE(record->state() == RecordState::Complete);
        for (std::size_t i = 0; i < record->frame_count(); ++i) seen.push_back(digest(record->read(i)));
    }
    REQUIRE(seen.size() == 41);

    const auto check_damaged_at = [&](const std::string& bytes, std::size_t step) {
        file.replace(bytes);
        const auto record = open_record(file.path);
        CHECK(record->state() == RecordState::Damaged);
        REQUIRE(record->frame_count() == step);
        for (std::size_t i = 0; i < step; ++i) CHECK(digest(record->read(i)) == seen[i]);
        CHECK_THROWS_AS(record->read(step), std::runtime_error);
        CHECK_THROWS_AS(unexplained_decisions(*record), std::runtime_error);
    };
    const std::string step_10 = whole.substr(after[10], after[11] - after[10]);

    SUBCASE("пропал шаг из середины") {
        check_damaged_at(whole.substr(0, after[10]) + whole.substr(after[11]), 10);
    }
    SUBCASE("пропал последний шаг") {
        check_damaged_at(whole.substr(0, after[40]) + whole.substr(after[41]), 40);
    }
    SUBCASE("шаг повторён") {
        check_damaged_at(whole.substr(0, after[11]) + step_10 + whole.substr(after[11]), 11);
    }
    SUBCASE("лишнее после конца") { check_damaged_at(whole + "x", 41); }
    SUBCASE("испорчен заголовок шага: это не обрыв") {
        for (std::size_t i = 0; i < 20; ++i) {
            std::string bytes = whole;
            bytes[after[10] + i] = static_cast<char>(bytes[after[10] + i] ^ 1);
            check_damaged_at(bytes, 10);
        }
    }
    SUBCASE("испорчен любой байт конца") {
        for (std::size_t i = after[41]; i < whole.size(); ++i) {
            std::string bytes = whole;
            bytes[i] = static_cast<char>(bytes[i] ^ 1);
            check_damaged_at(bytes, 41);
        }
    }
}

TEST_CASE("запись: чужой, старый и отсутствующий файл") {
    const TempFile file("foreign");
    CHECK_THROWS_AS(open_record(file.path), std::runtime_error);
    file.replace("");
    CHECK_THROWS_AS(open_record(file.path), std::runtime_error);
    file.replace("просто текст, который никогда не был записью боя");
    CHECK_THROWS_WITH(open_record(file.path), doctest::Contains("это не запись боя"));

    record_battle(file.path, 0.1);
    std::string bytes = file.bytes();
    bytes[12] = static_cast<char>(bytes[12] ^ 1);  // отпечаток типов
    file.replace(bytes);
    CHECK_THROWS_WITH(open_record(file.path), doctest::Contains("другой версией"));
}

TEST_CASE("журнал: ошибки вызова и записи") {
    const OneFighter one;
    const TempFile file("misuse");
    const auto journal = make_journal(file.path);
    CHECK_THROWS_AS(journal->record(one.frame(0)), std::logic_error);
    CHECK_THROWS_AS(journal->finish(), std::logic_error);
    journal->begin(OneFighter::setup(), {});
    CHECK_THROWS_AS(journal->begin(OneFighter::setup(), {}), std::logic_error);
    CHECK_THROWS_AS(journal->record(one.frame(1)), std::logic_error);  // пропущен кадр 0
    journal->record(one.frame(0));
    CHECK_THROWS_AS(journal->record(one.frame(0)), std::logic_error);
    CHECK_THROWS_AS(journal->record({Clock{1, 20}, {}, {}, {}, {}, {}}), std::logic_error);
    journal->finish();
    CHECK_THROWS_AS(journal->record(one.frame(1)), std::logic_error);

    const auto nowhere = make_journal(file.path / "нет такой папки" / "бой");
    CHECK_THROWS_AS(nowhere->begin({}, {}), std::runtime_error);
}

TEST_CASE("журнал: пустой путь значит не записывать") {
    const auto journal = make_journal({});
    journal->begin({}, {});
    journal->record({});
    CHECK_NOTHROW(journal->finish());
}

TEST_CASE("запись: доклад голосом читается как был") {
    OneFighter world;
    world.events.push_back({FighterId{0}, ReportGiven{FighterId{0}, FighterId{0}, ReportKind::LowAmmo, {1, 2, 3}, 4.0f, 0.5f, Vec3{7, 8, 9}, {5, 6, 7}, 50.0f}});
    const TempFile file("report");
    const auto journal = make_journal(file.path);
    journal->begin(OneFighter::setup(), lively::make_catalog());
    journal->record(world.frame(0));
    journal->finish();
    CHECK(digest(open_record(file.path)->read(0)) == digest(world.frame(0)));
}
