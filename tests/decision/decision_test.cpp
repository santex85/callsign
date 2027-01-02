#include "callsign/decision/decision.hpp"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <functional>
#include <map>
#include <numeric>
#include <optional>
#include <set>
#include <string>

#include "callsign/data/loader.hpp"
#include "doctest/doctest.h"

using namespace callsign;

namespace {

const std::filesystem::path data_dir = CALLSIGN_DATA_DIR;

const Catalog& catalog() {
    static const Catalog all = make_data()->load_catalog(data_dir);
    return all;
}

const ParameterTable& numbers() {
    static const ParameterTable table = make_data()->load_parameters(data_dir / "decision" / "numbers.toml");
    return table;
}

const DecisionPart& brain() {
    static const auto part = make_decision(catalog(), numbers());
    return *part;
}

WeaponId weapon(const std::string& name) {
    for (std::uint32_t i = 0; i < catalog().weapons.size(); ++i) {
        if (catalog().weapons[i].name == name) return {i};
    }
    throw std::invalid_argument(name);
}

// Обстановка, заданная вручную. Боец стоит в точке (50, 20), враг на севере.
struct Situation {
    Body self;
    Character character;
    FighterState state;
    Knowledge knowledge;
    Order order;
    ActionProgress activity;
    std::vector<CoverSpot> covers;
    std::uint64_t seed = 1;
    Tick tick = 1000;
    std::optional<float> since_shot_s;
    std::vector<Vec3> blocked_shots;
    std::vector<OwnWay> own_at;

    Situation() {
        self.pose = {{50.0f, 20.0f, 0.0f}, 1.57f, Stance::Standing, false};
        self.loadout = {weapon("АК-74"), 30, 120, weapon("РГД-5"), 0, 2};
    }
    DecisionInput input() const {
        return {{tick, 20}, {seed, 7}, self, character, state, knowledge, order, activity, covers, {seed / 1000, 3}, since_shot_s, blocked_shots, own_at};
    }
    Decision decide() const { return brain().decide(input()); }

    Situation& as(const std::string& name) {
        static const auto all = make_data()->load_fighters(data_dir / "common" / "fighters.toml", catalog());
        const auto found = std::find_if(all.begin(), all.end(), [&](const FighterSpec& f) { return f.name == name; });
        REQUIRE(found != all.end());
        character = found->character;
        state = found->state;
        return *this;
    }
    // Чужой и угроза от него. seen: видит прямо сейчас.
    Situation& enemy(float metres, bool seen = true, float confidence = 1.0f, float danger = 0.7f) {
        Contact c;
        c.id = knowledge.next_contact_id++;
        if (seen) c.subject = FighterId{9};
        c.side = Side::Theirs;
        c.last_position = self.pose.position + Vec3{0.0f, metres, 0.0f};
        c.position_error_m = 1.0f;
        c.confidence = confidence;
        c.last_noticed = seen ? tick : tick - 200;
        knowledge.contacts.push_back(c);
        Threat t;
        t.direction = {0.0f, 1.0f, 0.0f};
        t.source = c.last_position;
        t.confidence = confidence;
        t.danger = danger;
        t.saved_by = {Protection::Parapet, Protection::Smoke};
        t.can_respond = CanRespond::Yes;
        knowledge.threats.push_back(t);
        return *this;
    }
    Situation& shelling(bool incoming = false) {
        Threat t;
        t.direction = {0.0f, 1.0f, 0.0f};
        t.confidence = 1.0f;
        t.danger = 0.8f;
        t.saved_by = {Protection::Trench, Protection::Overhead};
        t.can_respond = CanRespond::No;
        if (incoming) t.time_to_react_s = 2.0f;
        knowledge.threats.push_back(t);
        return *this;
    }
    Situation& in_trench() {
        covers.push_back({self.pose.position, Stance::Standing, {Protection::Parapet, Protection::Trench}, 0.0f, true, true});
        return *this;
    }
    Situation& trench_at(Vec3 place) {
        covers.push_back({place, Stance::Standing, {Protection::Parapet, Protection::Trench}, length(place - self.pose.position), false, true});
        return *this;
    }
    Situation& way_back() {
        for (float y = 18.0f; y > 0.0f; y -= 1.0f) knowledge.familiar.push_back({{50.0f, y, 0.0f}, 1.2f});
        return *this;
    }
    Situation& doing(ActionKind kind, float elapsed_s, Vec3 target = {}, Stance stance = Stance::Standing, ActionPhase phase = ActionPhase::Running) {
        activity = {{kind, target, stance}, phase, elapsed_s, {}, 0};
        return *this;
    }
};

bool has_argument(const Reason& reason, Argument argument) {
    return std::any_of(reason.arguments.begin(), reason.arguments.end(), [&](const WeighedArgument& a) { return a.argument == argument; });
}

float weight(const Reason& reason, Argument argument) {
    for (const WeighedArgument& a : reason.arguments) {
        if (a.argument == argument) return a.weight;
    }
    return 0.0f;
}

const RejectedOption* rejected(const Decision& decision, ActionKind kind) {
    const auto found = std::find_if(decision.rejected.begin(), decision.rejected.end(), [&](const RejectedOption& r) { return r.action.kind == kind; });
    return found == decision.rejected.end() ? nullptr : &*found;
}

// В какой доле из ста зёрен решение такое.
double share(Situation s, const std::function<bool(const Decision&)>& test) {
    int yes = 0;
    for (s.seed = 1; s.seed <= 100; ++s.seed) yes += test(s.decide()) ? 1 : 0;
    return yes / 100.0;
}

double share(const Situation& s, ActionKind kind) {
    return share(s, [&](const Decision& d) { return d.action.kind == kind; });
}

bool goes_back(const Decision& d) { return d.action.kind == ActionKind::MoveTo && d.action.target.y < 15.0f; }

// Одна пуля, дальше тихо. Через сколько секунд выглянет. Подавление спадает одинаково у всех: здесь сравниваем только решение.
double hidden_for(const std::string& name, std::uint64_t seed) {
    Situation s;
    s.as(name).in_trench().enemy(70.0f, false, 0.7f);
    for (int i = 0; i < 300; ++i) {
        const float t = 0.35f * static_cast<float>(i);
        s.state.suppression = 0.8f * std::exp(-t / 12.5f);
        s.tick = 1000 + 7 * i;
        s.doing(ActionKind::Wait, t);
        s.seed = seed * 1000 + static_cast<std::uint64_t>(i);
        if (s.decide().action.kind != ActionKind::Wait) return t;
    }
    return 105.0;
}

double mean_hidden(const std::string& name) {
    double sum = 0.0;
    for (std::uint64_t seed = 1; seed <= 20; ++seed) sum += hidden_for(name, seed);
    return sum / 20.0;
}

}  // namespace

TEST_CASE("в любой обстановке есть причина, отвергнутые варианты и честный счёт") {
    Random random(5, 5);
    const auto pick = [&](int count) { return static_cast<int>(random.next() % static_cast<std::uint32_t>(count)); };
    int named_reasons = 0;
    for (int i = 0; i < 20000; ++i) {
        CAPTURE(i);
        Situation s;
        s.seed = random.next();
        for (float* trait : {&s.character.composure, &s.character.discipline, &s.character.initiative, &s.character.care,
                             &s.character.observation, &s.character.endurance, &s.state.suppression, &s.state.fear, &s.state.fatigue,
                             &s.state.trust_in_commander, &s.state.experience}) {
            *trait = random.unit();
        }
        s.state.fear_stage = static_cast<FearStage>(pick(3));
        s.self.pose.stance = static_cast<Stance>(pick(3));
        s.self.pose.exposed = pick(3) == 0;
        s.self.loadout.rounds_loaded = pick(3) * 15;
        s.self.loadout.rounds_spare = pick(3) * 30;
        s.self.loadout.grenades = pick(3);
        s.self.loadout.grenade = weapon(pick(2) ? "Ф-1" : "РГД-5");
        for (int k = pick(3); k > 0; --k) s.enemy(random.between(3.0f, 120.0f), pick(2) == 0, random.unit(), random.unit());
        if (pick(4) == 0) s.shelling(pick(2) == 0);
        if (pick(2)) s.in_trench();
        if (pick(2)) s.trench_at({random.between(20.0f, 80.0f), random.between(5.0f, 35.0f), 0.0f});
        if (pick(2)) s.way_back();
        if (pick(4) == 0) s.state.wounds.push_back({BodyRegion::Arm, 0.2f, random.unit()});
        s.order = {static_cast<OrderKind>(pick(7)), {random.between(0.0f, 100.0f), random.between(0.0f, 100.0f), 0.0f}, 5.0f, static_cast<RiskLimit>(pick(3))};
        s.doing(static_cast<ActionKind>(pick(8)), random.between(0.0f, 10.0f), {random.between(0.0f, 100.0f), 10.0f, 0.0f},
                static_cast<Stance>(pick(3)), static_cast<ActionPhase>(pick(4)));

        const Decision d = s.decide();
        CHECK_FALSE(d.reason.text.empty());
        CHECK(d.reason.text.back() != ' ');
        REQUIRE_FALSE(d.rejected.empty());
        CHECK(d.rejected.size() <= 5);
        const auto honest = [](float score, const Reason& reason) {
            const float sum = std::accumulate(reason.arguments.begin(), reason.arguments.end(), 0.0f,
                                              [](float total, const WeighedArgument& a) { return total + a.weight; });
            return std::isfinite(score) && std::abs(score - sum) < 1e-3f;
        };
        CHECK(honest(d.score, d.reason));
        float above = d.score;
        for (const RejectedOption& r : d.rejected) {
            CHECK(honest(r.score, r.reason));
            CHECK(r.score <= above + 1e-6f);  // начатое дело приравнивает к лучшему: сумма сходится с погрешностью
            CHECK_FALSE(r.reason.text.empty());
            above = r.score;
        }
        if (d.keep_current) {
            CHECK(s.activity.phase == ActionPhase::Running);
            CHECK(d.action.kind == s.activity.action.kind);
        }
        // Названная причина это довод, который и правда за этот выбор, а не против него.
        static const std::map<std::string, Argument> meaning = {
            {"командиру верит", Argument::Trust},          {"командиру не верит", Argument::Trust},
            {"приказ", Argument::Order},                   {"приказано держать место", Argument::Order},
            {"высунуться опасно", Argument::Threat},       {"бежать по открытому опасно", Argument::Threat},
            {"страшно оставаться", Argument::State},       {"прижат огнём", Argument::State},
            {"надо понять, что там", Argument::Knowledge}, {"там свои", Argument::Knowledge},
            {"отсюда можно отвечать", Argument::Cover},    {"укрыться тут негде", Argument::Threat}};
        for (const RejectedOption& r : d.rejected) {
            const auto named = meaning.find(r.reason.text.substr(r.reason.text.find(": ") + 2));
            if (named == meaning.end()) continue;
            ++named_reasons;
            CHECK(weight(d.reason, named->second) > weight(r.reason, named->second));
        }
        // Невозможное не выбирает.
        if (d.action.kind == ActionKind::Shoot) CHECK(s.self.loadout.rounds_loaded > 0);
        if (d.action.kind == ActionKind::Reload) CHECK(s.self.loadout.rounds_spare > 0);
        if (d.action.kind == ActionKind::ThrowGrenade) CHECK(s.self.loadout.grenades > 0);
        if (d.action.kind == ActionKind::BandageSelf) CHECK_FALSE(s.state.wounds.empty());
        if (s.state.fear_stage == FearStage::Apathetic) CHECK(has_argument(d.reason, Argument::State));
        // Одинаковый вход даёт одинаковый ответ, а чужая сторона решает по тем же правилам.
        if (i % 20 == 0) {
            const Decision again = s.decide();
            CHECK(again.score == d.score);
            CHECK(again.reason.text == d.reason.text);
            s.self.side = Side::Theirs;
            for (Contact& c : s.knowledge.contacts) c.side = Side::Ours;
            CHECK(s.decide().score == d.score);
        }
    }
    CHECK(named_reasons > 10000);
}

TEST_CASE("одна и та же пуля: новичок лежит дольше, но не каждый раз") {
    const double veteran = mean_hidden("Мастер"), novice = mean_hidden("Малёк");
    MESSAGE("Мастер ", veteran, " с, Малёк ", novice, " с");
    CHECK(novice > 1.2 * veteran);
    std::set<double> veterans, novices;
    for (std::uint64_t seed = 1; seed <= 40; ++seed) {
        veterans.insert(hidden_for("Мастер", seed));
        novices.insert(hidden_for("Малёк", seed));
    }
    CHECK(*novices.begin() < *veterans.rbegin());  // иногда новичок держится лучше опытного
}

TEST_CASE("каждая из шести черт что-то меняет") {
    Situation s;
    s.in_trench().way_back().enemy(40.0f, false);
    s.order = {OrderKind::Hold, s.self.pose.position, 5.0f, RiskLimit::Normal};
    s.state.fear = 0.5f;
    s.state.fatigue = 0.5f;
    s.state.wounds.push_back({BodyRegion::Arm, 0.2f, 0.6f});
    Contact friendly;
    friendly.side = Side::Ours;
    friendly.confidence = 1.0f;
    s.knowledge.contacts.push_back(friendly);
    s.doing(ActionKind::Wait, 10.0f);
    const auto scores = [](const Situation& situation) {
        const Decision d = situation.decide();
        float sum = d.score;
        for (const RejectedOption& r : d.rejected) sum += r.score;
        return sum;
    };
    for (float Character::* trait : {&Character::composure, &Character::discipline, &Character::initiative, &Character::care,
                                     &Character::observation, &Character::endurance}) {
        Situation low = s, high = s;
        low.character.*trait = 0.0f;
        high.character.*trait = 1.0f;
        CHECK(std::abs(scores(low) - scores(high)) > 0.02f);
    }
}

TEST_CASE("приказ это один из доводов: держит, но не любой ценой") {
    Situation s;
    s.in_trench().way_back().enemy(25.0f, false, 1.0f, 0.9f);
    s.state.fear = 0.6f;
    s.state.fear_stage = FearStage::SelfFocused;
    s.doing(ActionKind::Wait, 1.0f);
    const Decision free = s.decide();
    REQUIRE(rejected(free, ActionKind::MoveTo));

    s.order = {OrderKind::Hold, s.self.pose.position, 5.0f, RiskLimit::Normal};
    CHECK(share(s, goes_back) < 0.1);
    const Decision stays = s.decide();
    const RejectedOption* leaving = rejected(stays, ActionKind::MoveTo);
    REQUIRE(leaving);
    CHECK(weight(leaving->reason, Argument::Order) < 0.0f);
    CHECK(leaving->score < rejected(free, ActionKind::MoveTo)->score - 0.2f);
    CHECK(leaving->reason.text == "Не отхожу: приказано держать место");

    s.state.fear = 0.95f;  // сорвался: отвести людей может командир, а сам уходит только такой
    s.state.fear_stage = FearStage::Apathetic;
    s.character.initiative = 1.0f;
    const Decision leaves = s.decide();
    CHECK(goes_back(leaves));
    CHECK(weight(leaves.reason, Argument::Order) < 0.0f);  // о приказе помнит и всё равно уходит

    SUBCASE("дисциплинированного держит сильнее") {
        Situation loose = s;
        s.character.discipline = 1.0f;
        loose.character.discipline = 0.0f;
        CHECK(share(s, goes_back) < 0.1);
        CHECK(share(loose, goes_back) > 0.9);
    }
    SUBCASE("доверие и предел риска это отдельные доводы") {
        s.state.trust_in_commander = 1.0f;
        s.order.risk = RiskLimit::SparePeople;
        const Decision d = s.decide();
        std::set<Argument> seen;
        for (const WeighedArgument& a : d.reason.arguments) seen.insert(a.argument);
        for (const RejectedOption& r : d.rejected) {
            for (const WeighedArgument& a : r.reason.arguments) seen.insert(a.argument);
        }
        CHECK(seen.contains(Argument::Trust));
        CHECK(seen.contains(Argument::RiskLimit));
    }
}

TEST_CASE("без опасности идёт, куда приказано, а под пулями прыгает в ближний окоп") {
    Situation s;
    s.order = {OrderKind::Take, {70.0f, 20.0f, 0.0f}, 2.0f, RiskLimit::Normal};
    Decision d = s.decide();
    CHECK(d.action.kind == ActionKind::MoveTo);
    CHECK(d.action.target == s.order.place);

    // Приказа нет: из двух окопов выбирает ближний.
    s.order = {};
    s.enemy(60.0f).trench_at({50.0f, 3.0f, 0.0f}).trench_at({50.0f, 22.0f, 0.0f});
    s.state.suppression = 0.9f;
    for (const char* name : {"Мастер", "Кремень", "Лис", "Малёк"}) {
        CAPTURE(name);
        const float suppression = s.state.suppression;
        s.as(name);
        s.state.suppression = suppression;
        CHECK(share(s, [](const Decision& each) { return each.action.kind == ActionKind::MoveTo && each.action.target.y == 22.0f; }) > 0.9);
    }
}

TEST_CASE("окоп в двух метрах: под сильным огнём прыгает в него, а не бежит к далёкой цели") {
    Situation s;
    s.order = {OrderKind::Take, {70.0f, 20.0f, 0.0f}, 2.0f, RiskLimit::Normal};
    s.enemy(60.0f).trench_at({50.0f, 3.0f, 0.0f}).trench_at({50.0f, 22.0f, 0.0f});
    s.state.suppression = 0.9f;
    for (const char* name : {"Мастер", "Кремень", "Лис", "Малёк"}) {
        CAPTURE(name);
        const float suppression = s.state.suppression;
        s.as(name);
        s.state.suppression = suppression;
        CHECK(share(s, [](const Decision& each) { return each.action.kind == ActionKind::MoveTo && each.action.target.y == 22.0f; }) > 0.9);
    }
}

TEST_CASE("в чистом поле под огнём падает, а начатый рывок под сильным огнём дольше пяти секунд не тянет") {
    Situation s;
    s.enemy(60.0f);
    s.state.suppression = 0.9f;
    // Просто падает или падает и сразу отвечает лёжа.
    CHECK(share(s, [](const Decision& d) { return d.action.kind != ActionKind::MoveTo && d.action.stance == Stance::Prone; }) > 0.9);

    s.order = {OrderKind::Take, {90.0f, 20.0f, 0.0f}, 2.0f, RiskLimit::Normal};
    s.knowledge.threats.front().danger = 1.0f;
    s.doing(ActionKind::MoveTo, 2.0f, s.order.place);
    s.activity.action.job = Job::Obey;
    CHECK(s.decide().keep_current);
    s.activity.elapsed_s = 4.6f;
    CHECK(share(s, [](const Decision& d) { return d.action.stance == Stance::Prone; }) > 0.7);
}

TEST_CASE("рывок не длиннее пяти секунд и под слабым огнём") {
    Situation s;
    s.knowledge = {};
    s.enemy(60.0f, false);
    s.state.suppression = 0.1f;
    s.order = {OrderKind::Take, {90.0f, 20.0f, 0.0f}, 2.0f, RiskLimit::AtAnyCost};
    s.character.discipline = 1.0f;
    s.state.trust_in_commander = 1.0f;
    s.doing(ActionKind::MoveTo, 2.0f, s.order.place);
    CHECK(s.decide().keep_current);
    s.doing(ActionKind::MoveTo, 4.6f, s.order.place);
    CHECK(share(s, [](const Decision& d) { return d.action.kind == ActionKind::MoveTo; }) < 0.1);
}

TEST_CASE("стреляет только по чужому, который ещё в строю") {
    Situation s;
    s.in_trench().enemy(50.0f);
    s.doing(ActionKind::Peek, 1.0f, {50.0f, 70.0f, 0.0f});
    CHECK(share(s, ActionKind::Shoot) > 0.9);
    Contact& c = s.knowledge.contacts.front();
    SUBCASE("свой") { c.side = Side::Ours; }
    SUBCASE("не понял, чей") { c.side.reset(); }
    SUBCASE("убит") { c.condition = Condition::Dead; }
    SUBCASE("выбыл") { c.condition = Condition::Incapacitated; }
    s.knowledge.threats.clear();
    CHECK(share(s, ActionKind::Shoot) == 0.0);
}

TEST_CASE("у противника свои и чужие наоборот") {
    Situation s;
    s.self.side = Side::Theirs;
    s.in_trench().enemy(50.0f);
    s.knowledge.contacts.front().side = Side::Ours;
    s.doing(ActionKind::Peek, 1.0f, {50.0f, 70.0f, 0.0f});
    CHECK(share(s, ActionKind::Shoot) > 0.9);
    s.knowledge.contacts.front().side = Side::Theirs;
    s.knowledge.threats.clear();
    CHECK(share(s, ActionKind::Shoot) == 0.0);
}

TEST_CASE("не стреляет, когда свой на линии огня, и только тогда") {
    Situation s;
    SUBCASE("наша сторона") {}
    SUBCASE("противник") { s.self.side = Side::Theirs; }
    s.in_trench().enemy(50.0f);
    s.knowledge.contacts.front().side = s.self.side == Side::Ours ? Side::Theirs : Side::Ours;
    s.doing(ActionKind::Peek, 1.0f, {50.0f, 70.0f, 0.0f});
    const auto with_friend = [&](Vec3 place, float error = 0.5f) {
        Situation t = s;
        Contact friendly;
        friendly.subject = FighterId{3};
        friendly.side = s.self.side;
        friendly.confidence = 1.0f;
        friendly.last_position = place;
        friendly.position_error_m = error;
        friendly.last_noticed = s.tick;  // видит его сейчас
        t.knowledge.contacts.push_back(friendly);
        return share(t, ActionKind::Shoot);
    };
    CHECK(with_friend({50.5f, 45.0f, 0.0f}) == 0.0);        // между ним и врагом
    CHECK(with_friend({50.0f, 90.0f, 0.0f}) == 0.0);        // сразу за врагом
    CHECK(with_friend({54.0f, 45.0f, 0.0f}, 4.0f) == 0.0);  // место своего знает плохо: не рискует
    CHECK(with_friend({54.0f, 45.0f, 0.0f}) > 0.9);         // в стороне
    CHECK(with_friend({50.0f, 10.0f, 0.0f}) > 0.9);         // за спиной
    CHECK(with_friend({53.0f, 20.0f, 0.0f}) > 0.9);         // рядом в окопе
}

TEST_CASE("стреляя, представляет врага в той позе, в какой запомнил") {
    Situation s;
    s.in_trench().enemy(50.0f);
    s.doing(ActionKind::Peek, 1.0f, {50.0f, 70.0f, 0.0f});
    for (const std::optional<Stance> stance : {std::optional<Stance>{}, std::optional{Stance::Prone}, std::optional{Stance::Standing}}) {
        s.knowledge.contacts.front().stance = stance;
        const Decision d = s.decide();
        REQUIRE(d.action.kind == ActionKind::Shoot);
        CHECK(d.action.target_stance == stance);
    }
}

TEST_CASE("свой вышел на линию или к месту разрыва: начатое не продолжает") {
    Situation s;
    s.in_trench().enemy(50.0f).enemy(50.0f);
    s.knowledge.contacts.back().last_position = {70.0f, 65.0f, 0.0f};
    const Vec3 first = s.knowledge.contacts.front().last_position, other = s.knowledge.contacts.back().last_position;
    Contact friendly;
    friendly.subject = FighterId{3};
    friendly.side = Side::Ours;
    friendly.confidence = 1.0f;
    friendly.last_noticed = s.tick;  // видит его сейчас

    SUBCASE("стрельба") {
        s.doing(ActionKind::Shoot, 0.5f, first);
        CHECK(s.decide().keep_current);
        friendly.last_position = {50.0f, 45.0f, 0.0f};
        s.knowledge.contacts.push_back(friendly);
        for (s.seed = 1; s.seed <= 50; ++s.seed) {
            const Decision d = s.decide();
            CHECK_FALSE((d.action.kind == ActionKind::Shoot && length(d.action.target - first) < 2.0f));
            CHECK_FALSE((d.keep_current && d.action.kind == ActionKind::Shoot));
        }
    }
    SUBCASE("граната") {
        s.self.loadout.grenades = 2;
        s.knowledge.contacts.erase(s.knowledge.contacts.begin(), s.knowledge.contacts.end());
        s.knowledge.threats.clear();
        s.enemy(20.0f, false);
        const Vec3 place = s.knowledge.contacts.front().last_position;
        s.doing(ActionKind::ThrowGrenade, 0.5f, place);
        CHECK(s.decide().keep_current);
        friendly.last_position = place + Vec3{2.0f, -2.0f, 0.0f};
        s.knowledge.contacts.push_back(friendly);
        CHECK(share(s, ActionKind::ThrowGrenade) == 0.0);
    }
    SUBCASE("одна закрытая цель не мешает стрелять по другой") {
        s.doing(ActionKind::Peek, 1.0f, first);
        friendly.last_position = {50.0f, 45.0f, 0.0f};
        s.knowledge.contacts.push_back(friendly);
        CHECK(share(s, [&](const Decision& d) { return d.action.kind == ActionKind::Shoot && d.action.target == other; }) > 0.9);
    }
}

TEST_CASE("свой рядом с одним врагом не мешает бросить гранату в другого") {
    Situation s;
    s.in_trench();
    Contact friendly;
    friendly.subject = FighterId{3};
    friendly.side = Side::Ours;
    friendly.confidence = 1.0f;
    s.self.loadout.grenades = 2;
    s.knowledge.contacts.clear();
    s.knowledge.threats.clear();
    s.enemy(20.0f, false).enemy(20.0f, false);
    const Vec3 open = {30.0f, 22.0f, 0.0f};
    s.knowledge.contacts.back().last_position = open;
    s.doing(ActionKind::Peek, 3.0f, {50.0f, 40.0f, 0.0f}, Stance::Standing, ActionPhase::Done);
    friendly.last_position = {55.0f, 45.0f, 0.0f};
    s.knowledge.contacts.push_back(friendly);
    CHECK(share(s, [&](const Decision& d) { return d.action.kind == ActionKind::ThrowGrenade && d.action.target == open; }) > 0.9);
}

TEST_CASE("неопознанный рядом с одним врагом не мешает бросить гранату в другого") {
    const auto at = [](const Situation& t, float x) {
        return share(t, [&](const Decision& d) { return d.action.kind == ActionKind::ThrowGrenade && std::abs(d.action.target.x - x) < 1.0f; });
    };
    Situation close;
    close.in_trench().enemy(20.0f, false).enemy(20.0f, false, 0.9f);
    close.knowledge.threats.pop_back();
    close.knowledge.contacts.back().last_position = {30.0f, 35.0f, 0.0f};
    close.self.loadout.grenades = 2;
    close.doing(ActionKind::Peek, 3.0f, {50.0f, 40.0f, 0.0f}, Stance::Standing, ActionPhase::Done);
    CHECK(at(close, 50.0f) > 0.9);
    Contact stranger;
    stranger.confidence = 1.0f;
    stranger.last_position = {58.0f, 40.0f, 0.0f};
    close.knowledge.contacts.push_back(stranger);
    CHECK(at(close, 30.0f) > 0.9);
}

TEST_CASE("враг там же, только дальше, чем казалось: целится туда же, а отошёл в сторону, это новая цель") {
    const auto moved = [](float error_m, Vec3 by) {
        Situation s;
        s.as("Сыч").in_trench().enemy(70.0f);
        s.doing(ActionKind::Shoot, 1.0f, s.knowledge.contacts[0].last_position);
        s.knowledge.contacts[0].position_error_m = error_m;
        s.knowledge.contacts[0].last_position = s.knowledge.contacts[0].last_position + by;
        s.knowledge.threats[0].source = s.knowledge.contacts[0].last_position;
        return s.decide();
    };
    // Он там же, просто дальше, чем казалось на слух: целится туда же.
    CHECK(moved(0.5f, {0.0f, 15.0f, 0.0f}).keep_current);
    // Знал точно, а враг уже в стороне: это новая цель.
    CHECK_FALSE(moved(0.5f, {20.0f, 0.0f, 0.0f}).keep_current);
}

TEST_CASE("место врага уточнилось, пока целился: дострелит по нему же, а не целится заново") {
    // Знал неточно: сдвиг в пределах ошибки это всё тот же враг.
    Situation s;
    s.as("Сыч").in_trench().enemy(70.0f);
    s.doing(ActionKind::Shoot, 1.0f, s.knowledge.contacts[0].last_position);
    s.knowledge.contacts[0].position_error_m = 8.0f;
    s.knowledge.contacts[0].last_position = s.knowledge.contacts[0].last_position + Vec3{8.0f, 0.0f, 0.0f};
    s.knowledge.threats[0].source = s.knowledge.contacts[0].last_position;
    CHECK(s.decide().keep_current);
}

TEST_CASE("погибший и почти забытый свой огню не мешают, раненый мешает") {
    Situation s;
    s.in_trench().enemy(50.0f);
    s.doing(ActionKind::Peek, 1.0f, {50.0f, 70.0f, 0.0f});
    Contact friendly;
    friendly.subject = FighterId{3};
    friendly.side = Side::Ours;
    friendly.confidence = 1.0f;
    friendly.last_position = {50.0f, 45.0f, 0.0f};
    friendly.last_noticed = s.tick;  // видит его сейчас
    SUBCASE("погибший") { friendly.condition = Condition::Dead; }
    SUBCASE("место помнит плохо, но в стороне") { friendly.last_position = {55.0f, 45.0f, 0.0f}, friendly.position_error_m = 5.0f; }
    SUBCASE("место совсем забыл, но в стороне") { friendly.last_position = {55.0f, 45.0f, 0.0f}, friendly.position_error_m = 40.0f; }
    s.knowledge.contacts.push_back(friendly);
    const bool clear = friendly.condition || friendly.position_error_m > 0.0f;
    CHECK(share(s, ActionKind::Shoot) == doctest::Approx(clear ? 1.0 : 0.0).epsilon(0.1));
    s.knowledge.contacts.back() = friendly;
    s.knowledge.contacts.back().last_position = {50.0f, 45.0f, 0.0f};
    s.knowledge.contacts.back().condition = Condition::Incapacitated;
    CHECK(share(s, ActionKind::Shoot) == 0.0);
}

TEST_CASE("свой, которого давно не видел, стрелять не запрещает, но и не забыт") {
    const auto with_friend = [](float error_m) {
        Situation s;
        s.in_trench().enemy(60.0f, false);
        s.knowledge.contacts.front().last_noticed = s.tick - 40;
        s.order = {OrderKind::Cover, {50.0f, 80.0f, 0.0f}, 5.0f, RiskLimit::Normal};
        Contact friendly;
        friendly.subject = FighterId{3};
        friendly.side = Side::Ours;
        friendly.confidence = 1.0f;
        friendly.last_position = {50.0f, 45.0f, 0.0f};
        friendly.position_error_m = error_m;
        s.knowledge.contacts.push_back(friendly);
        return s;
    };
    CHECK(share(with_friend(1.0f), ActionKind::Shoot) == 0.0);  // видел только что: он там и есть
    CHECK(share(with_friend(50.0f), ActionKind::Shoot) > 0.9);  // мог уйти куда угодно
    const auto wish = [&](float error_m) {
        const Decision d = with_friend(error_m).decide();
        if (d.action.kind == ActionKind::Shoot) return d.score;
        const RejectedOption* shot = rejected(d, ActionKind::Shoot);
        REQUIRE(shot);
        return shot->score;
    };
    CHECK(wish(10.0f) < wish(25.0f));
    CHECK(wish(25.0f) < wish(50.0f));
    // Врага видит, а этого своего перед ним нет: значит, он уже не на линии.
    Situation open = with_friend(1.0f);
    open.enemy(40.0f);
    CHECK(share(open, ActionKind::Shoot) > 0.9);
}

TEST_CASE("начал целиться: не бросает перед самым выстрелом, как бы долго ни вставал") {
    Situation s;
    s.in_trench().enemy(70.0f, false, 0.6f);  // пока вставал, потерял его из виду
    s.state.suppression = 0.85f;
    for (const float elapsed : {0.5f, 2.0f, 2.7f, 3.5f}) {
        CAPTURE(elapsed);
        s.doing(ActionKind::Shoot, elapsed, {50.0f, 90.0f, 0.0f}, Stance::Standing);
        s.since_shot_s.reset();
        CHECK(share(s, ActionKind::Shoot) > 0.9);
        s.since_shot_s = elapsed + 5.0f;  // стрелял, но до этого
        CHECK(share(s, ActionKind::Shoot) > 0.9);
    }
    s.doing(ActionKind::Shoot, 10.0f, {50.0f, 90.0f, 0.0f}, Stance::Standing);
    s.since_shot_s.reset();
    CHECK(share(s, ActionKind::Shoot) == 0.0);  // что-то мешает: дольше не старается
}

TEST_CASE("смотрит в одну сторону, а враг объявился в другой: сразу поворачивается к нему") {
    const auto looks_at = [](const Situation& s, float x) {
        return share(s, [x](const Decision& d) {
            return d.action.kind == ActionKind::Peek && !d.keep_current && std::abs(d.action.target.x - x) < 1.0f;
        });
    };
    Situation s;
    s.in_trench().enemy(50.0f);
    s.self.loadout.rounds_loaded = 0;  // стрелять ему сейчас нечем
    s.self.loadout.rounds_spare = 0;
    s.knowledge.contacts.back().last_position = {0.0f, 70.0f, 0.0f};
    s.doing(ActionKind::Peek, 1.0f, {50.0f, 70.0f, 0.0f});
    s.knowledge.contacts.back().last_noticed = s.tick;
    CHECK(looks_at(s, 0.0f) > 0.5);
    CHECK(share(s, [](const Decision& d) { return d.keep_current; }) == 0.0);  // туда, где никого, больше не смотрит
    s.knowledge.contacts.back().position_error_m = 25.0f;  // где он, понял плохо: может, там же, куда и смотрит
    CHECK(looks_at(s, 0.0f) == 0.0);
    s.knowledge.contacts.back().position_error_m = 1.0f;
    s.knowledge.contacts.back().last_noticed = s.tick - 40;  // знал об этом ещё до того, как начал смотреть
    CHECK(looks_at(s, 0.0f) == 0.0);
    s.knowledge.contacts.back().last_noticed = s.tick;
    s.enemy(50.0f);  // враги с двух сторон: между ними не мечется, досматривает
    CHECK(looks_at(s, 0.0f) == 0.0);
}

TEST_CASE("враг рядом и его не видно: на дне не отлёживается, а испуганный отлёживается") {
    const auto rises = [](const Decision& d) { return d.action.kind == ActionKind::Peek || d.action.kind == ActionKind::Shoot; };
    const auto lying = [&](float metres, float fear) {
        Situation s;
        s.in_trench().enemy(metres, false, 0.6f);
        s.self.pose.stance = Stance::Prone;
        s.state.suppression = 0.3f;
        s.state.fear = fear;
        s.doing(ActionKind::Wait, 1.0f, {}, Stance::Prone);
        return share(s, rises);
    };
    CHECK(lying(12.0f, 0.0f) > 0.9);
    CHECK(lying(70.0f, 0.0f) < 0.5);
    CHECK(lying(12.0f, 0.8f) < lying(12.0f, 0.0f) - 0.2);
}

TEST_CASE("под пулями новичка прижимает сильнее, чем обстрелянного") {
    const auto held_down = [](float experience, bool trench) {
        Situation s;
        if (trench) s.in_trench();
        s.enemy(50.0f, false);
        s.self.pose.stance = Stance::Prone;
        s.state.suppression = 0.5f;
        s.state.fear = 0.0f;
        s.state.experience = experience;
        s.doing(ActionKind::Wait, 8.0f, {}, Stance::Prone);
        const Decision d = s.decide();
        const RejectedOption* peek = rejected(d, ActionKind::Peek);
        REQUIRE((peek || d.action.kind == ActionKind::Peek));
        return -weight(peek ? peek->reason : d.reason, Argument::State);
    };
    for (const bool trench : {true, false}) {
        CAPTURE(trench);
        CHECK(held_down(0.0f, trench) > held_down(0.5f, trench));
        CHECK(held_down(0.5f, trench) > held_down(1.0f, trench));
    }
}

TEST_CASE("погибший свой не держит на месте") {
    Situation s;
    s.in_trench().way_back().enemy(25.0f, false, 1.0f, 0.9f);
    s.character.care = 1.0f;
    s.doing(ActionKind::Wait, 1.0f);
    const auto weight_of_leaving = [&] {
        const Decision d = s.decide();
        if (d.action.kind == ActionKind::MoveTo) return weight(d.reason, Argument::Character);
        const RejectedOption* r = rejected(d, ActionKind::MoveTo);
        REQUIRE(r);
        return weight(r->reason, Argument::Character);
    };
    const float alone = weight_of_leaving();
    Contact friendly;
    friendly.side = Side::Ours;
    friendly.confidence = 1.0f;
    friendly.last_position = {45.0f, 20.0f, 0.0f};
    s.knowledge.contacts.push_back(friendly);
    CHECK(weight_of_leaving() < alone);
    s.knowledge.contacts.back().condition = Condition::Dead;
    CHECK(weight_of_leaving() == doctest::Approx(alone));
}

TEST_CASE("враг далеко: не «вот-вот ворвётся»") {
    Situation near;
    near.in_trench().way_back().doing(ActionKind::Wait, 1.0f);
    near.state.fear = 0.2f;  // сильно испуганный об этом уже не думает
    Situation far = near;
    near.enemy(15.0f, false, 1.0f, 0.9f);
    far.enemy(400.0f, false, 1.0f, 0.9f);
    const auto named = [](const Decision& d) {
        if (d.reason.text.find("враг рядом, вот-вот ворвётся") != std::string::npos) return true;
        return std::any_of(d.rejected.begin(), d.rejected.end(),
                           [](const RejectedOption& r) { return r.reason.text.find("враг рядом, вот-вот ворвётся") != std::string::npos; });
    };
    CHECK(share(near, named) > 0.5);
    CHECK(share(far, named) == 0.0);
}

TEST_CASE("о доверии говорит верно, и когда уходит") {
    // При обычном весе доверие слабее самого приказа и первым не называется. Здесь оно весит, сколько может.
    ParameterTable loud = numbers();
    Parameter trust = loud.at("order_trust");
    trust.value = trust.max;
    loud.set("order_trust", trust);
    const auto believer = make_decision(catalog(), loud);
    Random random(56, 2);
    int doubting = 0;
    for (int i = 0; i < 5000; ++i) {
        Situation s;
        s.in_trench().way_back().enemy(random.between(10.0f, 60.0f), random.chance(0.5f), 1.0f, random.unit());
        s.order = {OrderKind::Take, {50.0f, 50.0f, 0.0f}, 5.0f, RiskLimit::Normal};
        s.character.initiative = random.unit();
        s.state.fear = random.unit();
        s.state.suppression = random.unit();
        s.state.trust_in_commander = random.chance(0.5f) ? 1.0f : 0.0f;
        s.seed = static_cast<std::uint64_t>(i) + 1;
        s.doing(ActionKind::Wait, 1.0f);
        const Decision d = believer->decide(s.input());
        std::vector<std::string> texts{d.reason.text};
        for (const RejectedOption& r : d.rejected) texts.push_back(r.reason.text);
        for (const std::string& text : texts) {
            if (text.ends_with("командиру верит")) CHECK(s.state.trust_in_commander == 1.0f);
            if (text.ends_with("командиру не верит")) { ++doubting; CHECK(s.state.trust_in_commander == 0.0f); }
        }
    }
    CHECK(doubting > 10);
}

TEST_CASE("настрой держится всё ожидание, хотя время копится неточно") {
    Situation s;
    s.in_trench().enemy(70.0f, false);
    s.state.suppression = 0.5f;
    std::set<float> nerves;
    float elapsed = 0.0f;
    for (int i = 1; i <= 24000; ++i) {
        elapsed += 1.0f / 20.0f;
        if (i % 500 != 0) continue;
        s.tick = 1000 + i;
        s.doing(ActionKind::Wait, elapsed);
        s.state.fear = 0.0f;
        const Decision d = s.decide();
        const RejectedOption* look = rejected(d, ActionKind::Peek);
        const Reason& reason = look ? look->reason : d.reason;
        nerves.insert(std::round(weight(reason, Argument::State) * 2.0f));  // порыв мал, настрой до 0,4
    }
    CHECK(nerves.size() <= 2);
}

TEST_CASE("по неопознанному стреляет, только если тот стреляет по нему") {
    Situation s;
    SUBCASE("наша сторона") {}
    SUBCASE("противник") { s.self.side = Side::Theirs; }
    s.in_trench().enemy(50.0f, false);
    Contact& who = s.knowledge.contacts.front();
    who.side.reset();
    who.subject = FighterId{9};  // видит его, но не узнал
    who.last_noticed = s.tick;
    s.doing(ActionKind::Peek, 3.0f, who.last_position, Stance::Standing, ActionPhase::Done);
    CHECK(share(s, ActionKind::Shoot) == 0.0);
    s.seed = 1;
    const Decision held = s.decide();
    CHECK_FALSE(rejected(held, ActionKind::Shoot));  // даже не думает об этом

    who.fired_at_me = s.tick - 20;
    CHECK(share(s, ActionKind::Shoot) > 0.5);
    who.fired_at_me = s.tick - 20 * 120;  // это было давно
    CHECK(share(s, ActionKind::Shoot) == 0.0);
    const Decision doubts = s.decide();
    REQUIRE(rejected(doubts, ActionKind::Shoot));
    CHECK(rejected(doubts, ActionKind::Shoot)->reason.text.find("не понял, чей он") != std::string::npos);

    // Узнал врага: сомнений нет.
    who.fired_at_me.reset();
    who.side = s.self.side == Side::Ours ? Side::Theirs : Side::Ours;
    CHECK(share(s, ActionKind::Shoot) > 0.8);
}

TEST_CASE("чья была пуля, боец мог ошибиться: давняя пуля уже не повод стрелять по неопознанному") {
    Situation s;
    SUBCASE("наша сторона") {}
    SUBCASE("противник") { s.self.side = Side::Theirs; }
    s.in_trench().enemy(50.0f, false);
    Contact& who = s.knowledge.contacts.front();
    who.side.reset();
    who.subject = FighterId{9};  // видит его, но не узнал
    who.last_noticed = s.tick;
    s.doing(ActionKind::Peek, 3.0f, who.last_position, Stance::Standing, ActionPhase::Done);
    who.fired_at_me = s.tick - 20;
    CHECK(share(s, ActionKind::Shoot) > 0.5);
    who.still_since = s.tick - 20;  // стрелял и упал: добивать, не зная, чей он, не станет
    CHECK(share(s, ActionKind::Shoot) < 0.1);
    who.still_since.reset();
    who.fired_at_me = s.tick - 20 * 20;
    CHECK(share(s, ActionKind::Shoot) < 0.1);
}

TEST_CASE("неопознанный похож на того, кто рядом с ним; дисциплинированный и опытный осторожнее") {
    Situation s;
    s.in_trench().enemy(50.0f, false);
    s.knowledge.contacts.front().side.reset();
    s.knowledge.contacts.front().fired_at_me = s.tick - 20 * 20;  // стрелял по нему, но давно: уже не уверен
    s.doing(ActionKind::Peek, 3.0f, s.knowledge.contacts.front().last_position, Stance::Standing, ActionPhase::Done);
    const auto wish = [](const Situation& t) {
        const Decision d = t.decide();
        if (d.action.kind == ActionKind::Shoot) return d.score;
        const RejectedOption* shot = rejected(d, ActionKind::Shoot);
        REQUIRE(shot);
        return shot->score;
    };
    const auto beside = [&](Side side) {
        Situation t = s;
        Contact other;
        other.subject = FighterId{3};
        other.side = side;
        other.confidence = 1.0f;
        other.last_position = {58.0f, 70.0f, 0.0f};  // от него в восьми метрах, от линии огня в стороне
        if (side == Side::Theirs) other.condition = Condition::Dead;  // чтобы целью не стал он сам
        t.knowledge.contacts.push_back(other);
        return wish(t);
    };
    CHECK(beside(Side::Ours) < wish(s) - 0.2f);
    CHECK(beside(Side::Theirs) > wish(s) + 0.2f);

    Situation strict = s, loose = s;
    strict.character.discipline = 1.0f;
    loose.character.discipline = 0.0f;
    CHECK(wish(strict) < wish(loose));
    strict.character.discipline = loose.character.discipline = 0.5f;
    strict.state.experience = 1.0f;
    loose.state.experience = 0.0f;
    CHECK(wish(strict) < wish(loose));
}

TEST_CASE("неопознанный на линии огня или у места броска удерживает") {
    Situation s;
    s.in_trench().enemy(50.0f);
    s.doing(ActionKind::Peek, 1.0f, {50.0f, 70.0f, 0.0f});
    const auto with_stranger = [](Situation t, Vec3 place, ActionKind kind) {
        Contact stranger;
        stranger.confidence = 1.0f;
        stranger.last_position = place;
        stranger.subject = FighterId{8};  // видит, но не узнал
        stranger.last_noticed = t.tick;
        t.knowledge.contacts.push_back(stranger);
        return share(t, kind);
    };
    CHECK(with_stranger(s, {50.5f, 40.0f, 0.0f}, ActionKind::Shoot) < 0.1);
    CHECK(with_stranger(s, {60.0f, 40.0f, 0.0f}, ActionKind::Shoot) > 0.9);  // в стороне

    Situation close;
    close.in_trench().enemy(20.0f, false);
    close.self.loadout.grenades = 2;
    close.doing(ActionKind::Peek, 3.0f, {50.0f, 40.0f, 0.0f}, Stance::Standing, ActionPhase::Done);
    CHECK(share(close, ActionKind::ThrowGrenade) > 0.9);
    CHECK(with_stranger(close, {58.0f, 40.0f, 0.0f}, ActionKind::ThrowGrenade) < 0.1);
    CHECK(with_stranger(close, {90.0f, 40.0f, 0.0f}, ActionKind::ThrowGrenade) > 0.9);
}

TEST_CASE("неопознанный перед одним врагом не мешает стрелять по другому") {
    const auto add = [](Situation& t, Vec3 place, std::optional<Side> side, Tick noticed, float confidence = 1.0f) {
        Contact c;
        c.id = static_cast<std::uint32_t>(t.knowledge.contacts.size());
        c.subject = FighterId{20u + c.id};
        c.side = side;
        c.confidence = confidence;
        c.last_position = place;
        c.last_noticed = noticed;
        t.knowledge.contacts.push_back(c);
    };
    const auto at = [](const Situation& t, ActionKind kind, float x) {
        return share(t, [&](const Decision& d) { return d.action.kind == kind && std::abs(d.action.target.x - x) < 1.0f; });
    };
    Situation s;
    s.in_trench().enemy(50.0f);
    add(s, {70.0f, 70.0f, 0.0f}, Side::Theirs, s.tick, 0.8f);
    s.doing(ActionKind::Peek, 1.0f, {50.0f, 70.0f, 0.0f});
    CHECK(at(s, ActionKind::Shoot, 50.0f) > 0.9);
    Situation blocked = s;
    add(blocked, {50.5f, 40.0f, 0.0f}, std::nullopt, s.tick);
    CHECK(at(blocked, ActionKind::Shoot, 70.0f) > 0.9);
}

TEST_CASE("неопознанный вышел к месту взрыва: гранату, которую ещё не бросил, не бросает") {
    Contact stranger;
    stranger.confidence = 1.0f;
    for (const float elapsed : {0.3f, 0.9f, 1.5f}) {
        CAPTURE(elapsed);
        Situation close;
        close.in_trench().enemy(20.0f, false);
        close.self.loadout.grenades = 2;
        close.doing(ActionKind::ThrowGrenade, elapsed, {50.0f, 40.0f, 0.0f}, Stance::Standing);
        CHECK(share(close, ActionKind::ThrowGrenade) > 0.9);
        stranger.last_position = {52.5f, 40.0f, 0.0f};
        close.knowledge.contacts.push_back(stranger);
        CHECK(share(close, ActionKind::ThrowGrenade) < 0.1);
    }
}

TEST_CASE("неопознанный вышел на линию огня: начатую стрельбу обрывает") {
    Contact stranger;
    stranger.confidence = 1.0f;
    stranger.subject = FighterId{8};  // видит, но не узнал
    for (const float elapsed : {0.3f, 0.9f, 1.5f}) {
        CAPTURE(elapsed);
        Situation s;
        s.in_trench().enemy(50.0f);
        s.doing(ActionKind::Shoot, elapsed, {50.0f, 70.0f, 0.0f}, Stance::Standing);
        CHECK(share(s, ActionKind::Shoot) > 0.9);
        stranger.last_position = {50.5f, 40.0f, 0.0f};
        stranger.last_noticed = s.tick;
        s.knowledge.contacts.push_back(stranger);
        CHECK(share(s, ActionKind::Shoot) < 0.1);
    }
}

TEST_CASE("помнит врага там, где стоит сам, а его не видно: под ноги себе не стреляет") {
    Situation s;
    s.in_trench().enemy(0.5f, false);
    s.doing(ActionKind::Peek, 3.0f, {50.0f, 60.0f, 0.0f}, Stance::Standing, ActionPhase::Done);
    CHECK(share(s, ActionKind::Shoot) == 0.0);
    CHECK(share(s, ActionKind::ThrowGrenade) == 0.0);
    Situation seen;
    seen.in_trench().enemy(1.5f);  // а кого видит в двух шагах, по тому стреляет
    seen.doing(ActionKind::Peek, 1.0f, {50.0f, 21.5f, 0.0f});
    CHECK(share(seen, ActionKind::Shoot) > 0.9);
}

TEST_CASE("у противника граната тоже не летит к своим") {
    Situation s;
    s.self.side = Side::Theirs;
    s.in_trench().enemy(20.0f, false);
    s.knowledge.contacts.front().side = Side::Ours;
    s.self.loadout.grenades = 2;
    s.doing(ActionKind::Peek, 3.0f, {50.0f, 40.0f, 0.0f}, Stance::Standing, ActionPhase::Done);
    CHECK(share(s, ActionKind::ThrowGrenade) > 0.9);
    Contact friendly;
    friendly.side = Side::Theirs;
    friendly.confidence = 1.0f;
    friendly.last_position = {55.0f, 38.0f, 0.0f};
    s.knowledge.contacts.push_back(friendly);
    CHECK(share(s, ActionKind::ThrowGrenade) == 0.0);
}

TEST_CASE("услышал выстрел рядом: не поднимается сразу, даже если давно сидит") {
    Situation s;
    s.in_trench().enemy(70.0f, false);
    s.doing(ActionKind::Wait, 30.0f);
    CHECK(share(s, ActionKind::Peek) > 0.9);
    s.knowledge.contacts.front().last_noticed = s.tick;
    CHECK(share(s, ActionKind::Peek) < 0.1);
    CHECK(share(s, ActionKind::Shoot) < 0.1);  // только слышал: это не «вижу врага»
}

TEST_CASE("по миномёту не стреляет, под подлёт не поднимается, на дно ложится") {
    Situation s;
    s.in_trench().shelling(true);
    s.covers.front().stance = Stance::Prone;
    s.doing(ActionKind::Wait, 30.0f);
    CHECK(share(s, [](const Decision& d) { return d.action.kind == ActionKind::ChangeStance && d.action.stance == Stance::Prone; }) > 0.9);
    CHECK(share(s, ActionKind::Shoot) == 0.0);
    s.self.pose.stance = Stance::Prone;
    CHECK(share(s, ActionKind::Peek) == 0.0);
    // Мина упала, тихо: в паузе выглядывает.
    s.knowledge.threats.front().time_to_react_s.reset();
    CHECK(share(s, ActionKind::Peek) > 0.5);
}

TEST_CASE("граната: из окопа бросает и ждёт взрыва внизу, без укрытия не бросает") {
    Situation s;
    s.enemy(20.0f, false);
    s.self.loadout.grenades = 2;
    s.doing(ActionKind::Peek, 3.0f, {50.0f, 40.0f, 0.0f}, Stance::Standing, ActionPhase::Done);
    for (const char* name : {"РГД-5", "Ф-1"}) {
        CAPTURE(name);
        s.self.loadout.grenade = weapon(name);
        Situation trench = s;
        trench.in_trench();
        CHECK(share(trench, ActionKind::ThrowGrenade) > 0.9);
        CHECK(share(s, ActionKind::ThrowGrenade) == 0.0);
        // Бугор, за которым можно только лежать, не укрытие от осколков.
        Situation bump = trench;
        bump.covers.front() = {s.self.pose.position, Stance::Prone, {Protection::Parapet}, 0.0f, true, false};
        CHECK(share(bump, ActionKind::ThrowGrenade) == 0.0);
        // Рядом с целью свой.
        Contact friendly;
        friendly.side = Side::Ours;
        friendly.confidence = 1.0f;
        friendly.last_position = {55.0f, 38.0f, 0.0f};
        trench.knowledge.contacts.push_back(friendly);
        CHECK(share(trench, ActionKind::ThrowGrenade) == 0.0);
    }
    SUBCASE("после броска") {
        s.in_trench();
        const Vec3 burst{50.0f, 40.0f, 0.0f};
        s.doing(ActionKind::ThrowGrenade, 1.2f, burst, Stance::Standing, ActionPhase::Done);
        const Decision d = s.decide();
        REQUIRE(d.action.kind == ActionKind::Wait);
        CHECK(d.action.target == burst);
        for (const float t : {0.5f, 2.0f, 4.2f}) {
            s.doing(ActionKind::Wait, t, burst);
            CHECK(share(s, [](const Decision& each) { return each.keep_current; }) == 1.0);
        }
        // Если всё-таки высунут, ложится и не забывает, чего ждёт.
        s.self.pose.exposed = true;
        s.doing(ActionKind::ThrowGrenade, 1.2f, burst, Stance::Standing, ActionPhase::Done);
        const Decision down = s.decide();
        CHECK(down.action.kind == ActionKind::ChangeStance);
        CHECK(down.action.target == burst);
        s.self.pose.exposed = false;
        s.doing(ActionKind::ChangeStance, 0.4f, burst, down.action.stance, ActionPhase::Done);
        CHECK(s.decide().action.target == burst);
        CHECK(s.decide().action.kind == ActionKind::Wait);
    }
}

TEST_CASE("взялся за гранату: бросает, что бы вокруг ни случилось") {
    const auto keeps = [](const Situation& each) { return share(each, [](const Decision& d) { return d.keep_current; }); };
    const Vec3 burst{50.0f, 40.0f, 0.0f};
    Situation s;
    s.in_trench().enemy(20.0f, false);
    s.self.loadout.grenades = 1;
    s.self.pose.stance = Stance::Crouching;
    s.doing(ActionKind::ThrowGrenade, 1.5f, burst, Stance::Crouching);
    s.activity.grenade = GrenadeIn::Hand;

    SUBCASE("врага стало видно") {
        s.knowledge.contacts.front().subject = FighterId{9};
        s.knowledge.contacts.front().last_noticed = s.tick;
        CHECK(keeps(s) == 1.0);
    }
    SUBCASE("прошло больше времени, чем первый миг") {
        s.doing(ActionKind::ThrowGrenade, 4.0f, burst, Stance::Crouching);
        s.activity.grenade = GrenadeIn::Hand;
        CHECK(keeps(s) == 1.0);
    }
    SUBCASE("рядом бьют") {
        s.state.suppression = 1.0f;
        CHECK(keeps(s) == 1.0);
    }
    SUBCASE("летит мина") {
        s.shelling(true);
        CHECK(keeps(s) == 1.0);
        s.activity.grenade = GrenadeIn::Pouch;
        CHECK(keeps(s) < 0.1);
    }
    SUBCASE("враг пропал или перебежал") {
        s.knowledge.contacts.front().last_position = {70.0f, 60.0f, 0.0f};
        CHECK(keeps(s) == 1.0);
        s.knowledge.contacts.clear();
        CHECK(keeps(s) == 1.0);
    }
    SUBCASE("к месту взрыва вышел свой: не бросает") {
        Contact friendly;
        friendly.side = Side::Ours;
        friendly.confidence = 1.0f;
        friendly.last_position = {53.0f, 38.0f, 0.0f};
        s.knowledge.contacts.push_back(friendly);
        CHECK(keeps(s) == 0.0);
        CHECK(share(s, ActionKind::ThrowGrenade) == 0.0);  // и заново не начинает
        const Decision d = s.decide();
        const RejectedOption* dropped = rejected(d, ActionKind::ThrowGrenade);
        REQUIRE(dropped);
        CHECK(weight(dropped->reason, Argument::Knowledge) < -2.0f);  // там свои: дороже двух собственных жизней
    }
    SUBCASE("к месту взрыва вышел неопознанный: решает заново") {
        Contact unknown;
        unknown.confidence = 1.0f;
        unknown.last_position = {53.0f, 38.0f, 0.0f};
        s.knowledge.contacts.push_back(unknown);
        s.state.suppression = 0.5f;
        CHECK(keeps(s) < 0.1);
    }
    SUBCASE("граната уже летит: прячется и ждёт взрыва, даже если на поясе есть ещё") {
        s.activity.grenade = GrenadeIn::Air;
        for (const int left : {0, 1}) {
            for (const bool exposed : {false, true}) {
                CAPTURE(left);
                CAPTURE(exposed);
                s.self.loadout.grenades = left;
                s.self.pose.exposed = exposed;
                CHECK(share(s, exposed ? ActionKind::ChangeStance : ActionKind::Wait) == 1.0);
                const Decision d = s.decide();
                CHECK(d.action.target == burst);
                CHECK(weight(d.reason, Argument::Threat) > 0.0f);
                for (const RejectedOption& other : d.rejected) CHECK(other.reason.text.find("в руке") == std::string::npos);
            }
        }
    }
}

TEST_CASE("только достаёт гранату, а рядом бьют: прячется") {
    Situation s;
    s.in_trench().enemy(20.0f, false);
    s.self.loadout.grenades = 1;
    s.self.pose.stance = Stance::Crouching;
    s.doing(ActionKind::ThrowGrenade, 1.5f, {50.0f, 40.0f, 0.0f}, Stance::Crouching);
    s.activity.grenade = GrenadeIn::Pouch;  // чека на месте
    s.state.suppression = 1.0f;
    CHECK(share(s, [](const Decision& d) { return d.keep_current; }) < 0.1);
}

TEST_CASE("лёжа гранату не бросают: опасность броска считает для позы, до которой подняться") {
    // Что думает о броске, выбрал он его или отверг.
    const auto danger_of_throwing = [](const Situation& each) {
        const Decision d = each.decide();
        if (d.action.kind == ActionKind::ThrowGrenade) return weight(d.reason, Argument::Threat);
        const RejectedOption* other = rejected(d, ActionKind::ThrowGrenade);
        REQUIRE(other);
        return weight(other->reason, Argument::Threat);
    };
    Situation s;
    s.enemy(27.0f, false);
    s.self.loadout.grenades = 1;
    s.self.pose.stance = Stance::Prone;
    const float lying = danger_of_throwing(s);
    // Поднялся на колено, и опасность та же: на полпути ничего нового не узнал.
    s.self.pose.stance = Stance::Crouching;
    CHECK(danger_of_throwing(s) == doctest::Approx(lying));
}

TEST_CASE("в тишине начатую перевязку случайный порыв не сбивает, и под огнём в окопе её заканчивает") {
    const auto dropped = [](Situation each) {
        int times = 0;
        for (each.seed = 1; each.seed <= 2000; ++each.seed) times += each.decide().keep_current ? 0 : 1;
        return times;
    };
    Situation s;
    s.in_trench();
    s.doing(ActionKind::BandageSelf, 20.0f);
    SUBCASE("тихо: случайно стрелять наугад не встаёт") {
        s.as("Лис").enemy(60.0f, false, 0.5f).state.wounds.push_back({BodyRegion::Arm, 0.05f, 0.05f});
        CHECK(dropped(s) == 0);
    }
    SUBCASE("прижали огнём: в окопе всё равно заканчивает") {
        s.state.wounds.push_back({BodyRegion::Arm, 0.05f, 0.05f});
        s.enemy(60.0f, false);
        s.state.suppression = 1.0f;
        CHECK(dropped(s) == 0);
    }
    SUBCASE("приказ идти: сначала заканчивает, потом идёт") {
        s.as("Мастер").state.wounds.push_back({BodyRegion::Arm, 0.05f, 0.5f});
        s.order = {OrderKind::Take, {50.0f, 0.0f, 0.0f}, 5.0f, RiskLimit::Normal};
        s.way_back();
        CHECK(dropped(s) == 0);
        s.state.wounds.clear();
        s.activity.phase = ActionPhase::Done;
        CHECK(share(s, ActionKind::MoveTo) > 0.9);
    }
}

TEST_CASE("за бугром, миномёт бьёт в стороне: начатую перевязку не бросает, чтобы лежать без дела") {
    Situation s;
    s.doing(ActionKind::BandageSelf, 20.0f);
    s.covers.push_back({s.self.pose.position, Stance::Prone, {Protection::Parapet}, 0.0f, true, true});
    s.self.pose.stance = Stance::Prone;
    s.enemy(60.0f, false, 1.0f, 0.3f).shelling();
    s.state.suppression = 0.4f;
    s.state.wounds.push_back({BodyRegion::Arm, 0.05f, 0.05f});
    CHECK(share(s, [](const Decision& d) { return d.keep_current; }) == 1.0);
}

TEST_CASE("перевязывается, а рядом вышел враг: стреляет, с пустым магазином заряжает") {
    Situation s;
    s.in_trench();
    s.doing(ActionKind::BandageSelf, 20.0f);
    s.as("Мастер").state.wounds.push_back({BodyRegion::Arm, 0.05f, 0.5f});
    SUBCASE("вышел враг: стреляет") {
        s.enemy(30.0f);
        CHECK(share(s, ActionKind::Shoot) > 0.9);
    }
    SUBCASE("враг рядом, а магазин пуст: заряжает") {
        s.enemy(20.0f).self.loadout.rounds_loaded = 0;
        CHECK(share(s, ActionKind::Reload) > 0.9);
    }
}

TEST_CASE("перевязывается на открытом месте, летит мина: бежит в окоп рядом") {
    Situation s;
    s.doing(ActionKind::BandageSelf, 20.0f);
    s.as("Мастер").state.wounds.push_back({BodyRegion::Arm, 0.05f, 0.5f});
    s.trench_at(s.self.pose.position + Vec3{4.0f, 0.0f, 0.0f}).shelling(true);
    CHECK(share(s, ActionKind::MoveTo) > 0.9);
}

TEST_CASE("в поле под летящей миной ложится и перевязывается дальше") {
    for (const char* name : {"Мастер", "Лис", "Малёк"}) {
        Situation s;
        s.as(name).shelling(true).state.wounds.push_back({BodyRegion::Arm, 0.05f, 0.5f});
        s.doing(ActionKind::BandageSelf, 20.0f);
        const auto lies_down = [](const Decision& d) { return !d.keep_current && d.action.kind == ActionKind::BandageSelf && d.action.stance == Stance::Prone; };
        CHECK(share(s, lies_down) > 0.9);
        s.doing(ActionKind::BandageSelf, 20.0f, {}, Stance::Prone);  // уже ложится: второй раз не велит
        CHECK(share(s, [](const Decision& d) { return d.keep_current; }) > 0.9);
    }
}

TEST_CASE("летит мина: лежащий с бинтом в дальний окоп не бежит") {
    for (const char* name : {"Мастер", "Спичка", "Малёк"}) {
        Situation s;
        s.as(name).shelling(true).trench_at(s.self.pose.position + Vec3{6.0f, 0.0f, 0.0f});
        s.state.wounds.push_back({BodyRegion::Arm, 0.05f, 0.5f});
        s.self.pose.stance = Stance::Prone;
        s.doing(ActionKind::BandageSelf, 40.0f, {}, Stance::Prone);
        CHECK(share(s, [](const Decision& d) { return d.keep_current; }) > 0.9);
    }
}

TEST_CASE("летит мина, окоп рядом: решительный приказ не бросает") {
    Situation s;
    s.as("Мастер").shelling(true).trench_at(s.self.pose.position + Vec3{6.0f, 0.0f, 0.0f});
    s.order = {OrderKind::Take, {50.0f, 35.0f, 0.0f}, 5.0f, RiskLimit::Normal};
    s.doing(ActionKind::MoveTo, 2.0f, {50.0f, 35.0f, 0.0f});
    CHECK(share(s, [](const Decision& d) { return d.keep_current; }) > 0.9);
}

TEST_CASE("начатую перевязку не бросает, чтобы лежать тут же без дела") {
    Situation s;
    s.in_trench().enemy(60.0f, false, 0.5f);
    s.covers.front() = {s.self.pose.position, Stance::Prone, {Protection::Parapet}, 0.0f, true, false};
    s.self.pose.stance = Stance::Prone;
    s.state.wounds.push_back({BodyRegion::Arm, 0.3f, 0.3f});
    // Появилась угроза, от которой это место не закрывает.
    s.shelling();
    s.doing(ActionKind::Wait, 0.5f);
    CHECK(share(s, ActionKind::BandageSelf) == 0.0);  // на виду не начинает
    s.doing(ActionKind::BandageSelf, 20.0f, {}, Stance::Prone);
    CHECK(share(s, ActionKind::BandageSelf) > 0.9);
    // Рядом место, которое закрывает и от неё: туда.
    s.trench_at(s.self.pose.position + Vec3{3.0f, 0.0f, 0.0f});
    CHECK(share(s, ActionKind::MoveTo) > 0.9);
}

TEST_CASE("слабую рану лечит, когда стихло, сильную сразу, но только в укрытии") {
    Situation s;
    s.enemy(60.0f, false);
    s.doing(ActionKind::Wait, 0.5f);
    s.state.suppression = 0.8f;
    s.state.wounds.push_back({BodyRegion::Arm, 0.15f, 0.15f});
    Situation trench = s;
    trench.in_trench();
    CHECK(share(trench, ActionKind::BandageSelf) < 0.1);
    CHECK(share(s, ActionKind::BandageSelf) == 0.0);

    Situation quiet = trench;
    quiet.state.suppression = 0.0f;
    quiet.knowledge.threats.front().confidence = quiet.knowledge.contacts.front().confidence = 0.2f;
    CHECK(share(quiet, ActionKind::BandageSelf) > 0.9);

    trench.state.wounds.front().bleeding = s.state.wounds.front().bleeding = 0.9f;
    CHECK(share(trench, ActionKind::BandageSelf) > 0.9);
    CHECK(share(s, ActionKind::BandageSelf) == 0.0);
}

TEST_CASE("на последних магазинах бережёт патроны: наугад стреляет неохотнее, с пустым перезаряжается") {
    Situation s;
    s.in_trench().enemy(25.0f, false);  // врага не видит
    const auto shot = [](const Situation& now) {
        const Decision d = now.decide();
        if (d.action.kind == ActionKind::Shoot) return RejectedOption{d.action, d.score, d.reason};
        const RejectedOption* other = rejected(d, ActionKind::Shoot);
        REQUIRE(other);
        return *other;
    };
    const RejectedOption plenty = shot(s);
    CHECK(weight(plenty.reason, Argument::Supplies) == 0.0f);
    s.self.loadout.rounds_spare = 0;
    const RejectedOption last = shot(s);
    CHECK(weight(last.reason, Argument::Supplies) < 0.0f);
    CHECK(last.score < plenty.score);

    // Кто бережёт: опытному выстрел наугад кажется менее стоящим.
    Situation master = s, match = s;
    master.as("Мастер");
    match.as("Спичка");
    CHECK(weight(shot(master).reason, Argument::Knowledge) < weight(shot(match).reason, Argument::Knowledge));

    s.self.loadout.rounds_spare = 30;
    s.self.loadout.rounds_loaded = 0;
    CHECK(share(s, ActionKind::Reload) > 0.9);
    CHECK(share(s, ActionKind::Shoot) == 0.0);
}

TEST_CASE("на открытом месте под огнём стоящий перестаёт стрелять раньше, чем лежащий") {
    Situation s;
    s.as("Сыч").enemy(60.0f, true, 1.0f, 1.0f);
    const auto stops_at = [&](Stance stance) {
        s.self.pose.stance = stance;
        for (s.state.suppression = 0.0f; s.state.suppression < 1.0f; s.state.suppression += 0.05f) {
            if (share(s, ActionKind::Shoot) < 0.5) break;
        }
        return s.state.suppression;
    };
    CHECK(stops_at(Stance::Standing) + 0.1f < stops_at(Stance::Prone));
}

TEST_CASE("в окопе к соседнему укрытию либо бежит, либо нет, но не мечется") {
    Situation s;
    s.as("Мастер").in_trench().enemy(60.0f, true, 1.0f, 1.0f);
    s.trench_at(s.self.pose.position + Vec3{2.5f, 0.0f, 0.0f});
    const Vec3 near = s.covers.back().position;

    SUBCASE("стреляет очередь: в соседнее не срывается") {
        for (const float pressed : {0.0f, 0.5f, 0.9f}) {
            s.state.suppression = pressed;
            s.doing(ActionKind::Shoot, 1.0f, s.knowledge.contacts[0].last_position);
            CHECK(share(s, ActionKind::MoveTo) < 0.05);
        }
    }
    SUBCASE("побежал, и рядом прошла пуля: добегает") {
        for (const float pressed : {0.0f, 0.5f, 1.0f}) {
            s.state.suppression = pressed;
            s.doing(ActionKind::MoveTo, 0.2f, near);
            Contact shot;  // только что услышал выстрел
            shot.last_position = {50.0f, 80.0f, 0.0f};
            shot.confidence = 1.0f;
            shot.last_noticed = s.tick;
            s.knowledge.contacts.push_back(shot);
            CHECK(share(s, [](const Decision& d) { return d.keep_current; }) > 0.95);
        }
    }
    SUBCASE("побежал, а магазин пуст: всё равно сначала добегает") {
        s.self.loadout.rounds_loaded = 0;
        s.doing(ActionKind::MoveTo, 0.2f, near);
        CHECK(share(s, [](const Decision& d) { return d.keep_current; }) > 0.9);
    }
}

TEST_CASE("начал ложиться: на полпути стрелять не встаёт") {
    Situation s;
    s.as("Сыч").enemy(60.0f);
    s.doing(ActionKind::ChangeStance, 0.5f, {}, Stance::Prone);
    CHECK(share(s, [](const Decision& d) { return d.keep_current; }) > 0.9);
    // Лёг: стреляет.
    s.self.pose.stance = Stance::Prone;
    s.doing(ActionKind::ChangeStance, 1.0f, {}, Stance::Prone, ActionPhase::Done);
    CHECK(share(s, ActionKind::Shoot) > 0.9);
}

TEST_CASE("на открытом месте с пустым магазином перезаряжается, а не смотрит") {
    Situation s;
    s.as("Сыч").enemy(60.0f);
    s.self.pose.stance = Stance::Prone;
    s.self.loadout.rounds_loaded = 0;
    CHECK(share(s, ActionKind::Reload) > 0.9);
    CHECK(share(s, ActionKind::Peek) < 0.05);
}

TEST_CASE("только что поднялся: сразу не прячется, но срочному это не мешает") {
    Situation s;
    s.as("Сыч").in_trench().enemy(50.0f, false);
    s.doing(ActionKind::Peek, 0.5f, {50.0f, 70.0f, 0.0f});
    CHECK(share(s, ActionKind::Wait) + share(s, ActionKind::ChangeStance) < 0.05);

    SUBCASE("рядом укрытие удобнее: сразу туда не бежит, а из негодного бежит") {
        s.state.suppression = 0.9f;
        s.covers.front().can_return_fire = false;
        s.trench_at(s.self.pose.position + Vec3{2.0f, 0.0f, 0.0f});
        CHECK(share(s, ActionKind::MoveTo) < 0.05);
        s.covers.front().gives = {};
        s.activity.phase = ActionPhase::Done;  // начатый взгляд досматривает
        CHECK(share(s, ActionKind::MoveTo) > 0.5);
    }
    SUBCASE("магазин пуст") {
        s.self.loadout.rounds_loaded = 0;
        CHECK(share(s, ActionKind::Reload) > 0.9);
    }
    SUBCASE("замахнулся гранатой: стрелять вместо броска не начинает") {
        s.self.loadout.grenades = 2;
        s.knowledge.contacts.front().last_position = {50.0f, 42.0f, 0.0f};
        s.doing(ActionKind::ThrowGrenade, 1.0f, {50.0f, 42.0f, 0.0f});
        CHECK(share(s, [](const Decision& d) { return d.keep_current; }) > 0.9);
    }
    SUBCASE("сильно течёт кровь") {
        s.self.loadout.bandages = 2;
        s.state.wounds.push_back({BodyRegion::Arm, 0.5f, 1.0f});
        s.state.blood_loss = 0.2f;
        s.activity.phase = ActionPhase::Done;  // начатый взгляд досматривает
        CHECK(share(s, ActionKind::BandageSelf) > 0.5);
    }
}

TEST_CASE("сорвавшийся замирает или бежит, причина это состояние") {
    Situation s;
    s.in_trench().way_back().enemy(40.0f);
    s.state.fear = 0.95f;
    s.state.fear_stage = FearStage::Apathetic;
    s.order = {OrderKind::Hold, s.self.pose.position, 5.0f, RiskLimit::Normal};
    Situation quiet = s, hasty = s;
    quiet.character = {0.5f, 1.0f, 0.0f, 0.5f, 0.5f, 0.5f};
    hasty.character = {0.5f, 0.0f, 1.0f, 0.5f, 0.5f, 0.5f};
    CHECK(share(quiet, ActionKind::Wait) > 0.9);
    CHECK(share(hasty, goes_back) > 0.9);
    CHECK(quiet.decide().reason.text.find("оцепенел") != std::string::npos);
    CHECK(weight(hasty.decide().reason, Argument::State) > 2.0f);
}

TEST_CASE("что только что не вышло, сразу не повторяет") {
    Situation s;
    s.in_trench().enemy(50.0f);
    s.doing(ActionKind::Peek, 2.0f, {50.0f, 70.0f, 0.0f});
    REQUIRE(s.decide().action.kind == ActionKind::Shoot);
    s.doing(ActionKind::Shoot, 0.5f, {50.0f, 70.0f, 0.0f}, Stance::Standing, ActionPhase::Failed);
    CHECK(share(s, ActionKind::Shoot) == 0.0);
}

TEST_CASE("пулю туда отсюда что-то заслонило: снова и снова туда не целится, а врага на виду бьёт") {
    Situation s;
    s.as("Якорь").in_trench().enemy(40.0f, false);
    const auto shoots = [](const Decision& d) { return d.action.kind == ActionKind::Shoot; };
    REQUIRE(share(s, shoots) > 0.0);
    const Vec3 there = s.knowledge.contacts.front().last_position;
    s.blocked_shots = {there + Vec3{1.0f, 0.0f, 0.0f}};
    CHECK(share(s, shoots) == 0.0);

    // Другой враг в стороне: о нём ничего плохого не знает.
    Situation other = s;
    other.enemy(60.0f, false);
    other.knowledge.contacts.back().last_position = {85.0f, 38.0f, 0.0f};
    other.knowledge.threats.pop_back();
    CHECK(share(other, [](const Decision& d) { return d.action.kind == ActionKind::Shoot && d.action.target.x > 70.0f; }) > 0.0);

    // Видит его сейчас: прежняя неудача не в счёт.
    s.knowledge.contacts.front().subject = FighterId{9};
    s.knowledge.contacts.front().last_noticed = s.tick;
    CHECK(share(s, shoots) > 0.5);
}

TEST_CASE("мина под ногами: ходить не хочет") {
    Situation s;
    s.order = {OrderKind::Take, {70.0f, 20.0f, 0.0f}, 2.0f, RiskLimit::Normal};
    REQUIRE(s.decide().action.kind == ActionKind::MoveTo);
    Threat t;
    t.danger = t.confidence = 1.0f;
    t.saved_by = {Protection::GoAround, Protection::StandStill};
    t.can_respond = CanRespond::Sometimes;
    s.knowledge.threats.push_back(t);
    const Decision d = s.decide();
    CHECK(d.action.kind != ActionKind::MoveTo);
    REQUIRE(rejected(d, ActionKind::MoveTo));
    CHECK(rejected(d, ActionKind::MoveTo)->reason.text == "Не иду, куда приказано: под ногами мина");
}

TEST_CASE("плохие числа видно при создании") {
    CHECK_THROWS_AS(make_decision(catalog(), ParameterTable{}), std::out_of_range);
    ParameterTable broken = numbers();
    Parameter prone = broken.at("exposure_prone");
    prone.value = 0.9;
    broken.set("exposure_prone", prone);
    CHECK_THROWS_AS(make_decision(catalog(), broken), std::invalid_argument);
    Catalog unfinished = catalog();
    unfinished.weapons[weapon("АК-74").value].numbers = {};
    CHECK_THROWS_AS(make_decision(unfinished, numbers()), std::out_of_range);
    CHECK_NOTHROW(make_decision(Catalog{}, numbers()));
}

TEST_CASE("занятое укрытие: туда, где кто-то уже лежит, не бежит, а выбирает свободное") {
    const auto neighbour = [](Vec3 place, float confidence, Condition condition = Condition::Active) {
        Contact c;
        c.id = 50;
        c.subject = FighterId{3};
        c.side = Side::Ours;
        c.last_position = place;
        c.confidence = confidence;
        c.last_noticed = 1000;
        c.condition = condition;
        return c;
    };
    // Куда собирается бежать: выбрал он это или только обдумал.
    const auto runs_to = [](const Situation& s) {
        const Decision d = s.decide();
        std::vector<Vec3> places;
        if (d.keep_current) places.push_back(s.activity.action.target);
        else if (d.action.kind == ActionKind::MoveTo) places.push_back(d.action.target);
        for (const RejectedOption& other : d.rejected) {
            if (other.action.kind == ActionKind::MoveTo) places.push_back(other.action.target);
        }
        REQUIRE(!places.empty());
        for (const Vec3 place : places) CHECK(place == places.front());
        return places.front();
    };
    Situation s;
    s.enemy(60);
    s.trench_at({53, 20, 0});
    s.trench_at({50, 12, 0});
    CHECK(runs_to(s) == Vec3{53, 20, 0});
    for (const Condition condition : {Condition::Active, Condition::Dead}) {
        Situation taken = s;
        taken.knowledge.contacts.push_back(neighbour({53.2f, 20, 0}, 1.0f, condition));
        CHECK(runs_to(taken) == Vec3{50, 12, 0});
        // И начатый бег туда не продолжает.
        taken.activity = {{ActionKind::MoveTo, {53, 20, 0}, Stance::Standing}, ActionPhase::Running, 2.0f, {}, 0};
        CHECK(runs_to(taken) == Vec3{50, 12, 0});
    }
    Situation beside = s, forgotten = s;
    beside.knowledge.contacts.push_back(neighbour({54.5f, 20, 0}, 1.0f));
    CHECK(runs_to(beside) == Vec3{53, 20, 0});
    forgotten.knowledge.contacts.push_back(neighbour({53, 20, 0}, 0.05f));
    CHECK(runs_to(forgotten) == Vec3{53, 20, 0});
}

namespace {

// Приказано прикрыть огнём то место, где враг. Самого врага боец не видит, заметил его ago_s назад.
Situation covering(float ago_s = 2.0f) {
    Situation s;
    s.in_trench().enemy(60.0f, false);
    s.knowledge.contacts[0].last_noticed = s.tick - static_cast<Tick>(ago_s * 20.0f);
    s.order = {OrderKind::Cover, {50.0f, 80.0f, 0.0f}, 5.0f, RiskLimit::Normal};
    return s;
}

bool fires(const Decision& d) { return d.action.kind == ActionKind::Shoot; }

}  // namespace

TEST_CASE("прикрывает огнём: бьёт туда, где врага не видно, а без приказа нет") {
    const Situation s = covering();
    const Decision d = s.decide();
    REQUIRE(fires(d));
    CHECK(d.action.target == Vec3{50.0f, 80.0f, 0.0f});
    CHECK(d.action.rounds >= 3);
    CHECK(d.action.rounds <= 5);
    CHECK(d.reason.text.starts_with("Прикрываю огнём"));
    CHECK(has_argument(d.reason, Argument::Order));
    Situation free = s;
    free.order = {};
    CHECK(free.decide().action.rounds == 0);
}

TEST_CASE("прикрывая, бьёт туда, откуда стреляют по нему, а по неопознанному нет: вдруг это свой") {
    Situation s = covering();
    s.knowledge.contacts[0].side.reset();
    s.knowledge.contacts[0].position_error_m = 20.0f;
    s.knowledge.contacts[0].last_position.y += 15.0f;
    CHECK_FALSE(fires(s.decide()));
    s.knowledge.contacts[0].fired_at_me = s.tick - 40;
    const Decision d = s.decide();
    REQUIRE(fires(d));
    CHECK(d.action.target == s.order.place);  // сам знает хуже командира
}

TEST_CASE("прикрывая, в сектор, где никого не помнит, не стреляет") {
    Situation s = covering();
    s.knowledge = {};
    CHECK_FALSE(fires(s.decide()));
    s = covering();
    s.order.place = {90.0f, 60.0f, 0.0f};  // враг есть, но не там
    CHECK(s.decide().action.rounds == 0);
}

TEST_CASE("притихшего держит одиночными, а между выстрелами ждёт") {
    Situation s = covering(15.0f);
    s.since_shot_s = 3.5f;
    Decision d = s.decide();
    REQUIRE(fires(d));
    CHECK(d.action.rounds == 1);
    s.since_shot_s = 0.5f;
    CHECK_FALSE(fires(s.decide()));
    s.since_shot_s = 60.0f;  // давно не стрелял: враг мог осмелеть
    d = s.decide();
    REQUIRE(fires(d));
    CHECK(d.action.rounds > 1);
    s = covering();  // враг подал признаки жизни
    s.since_shot_s = 3.5f;
    d = s.decide();
    REQUIRE(fires(d));
    CHECK(d.action.rounds > 1);
}

TEST_CASE("прикрывая, кто ещё не стрелял или стрелял давно, паузы не ждёт") {
    Situation s = covering(15.0f);
    s.as("Кремень");
    for (const ActionKind before : {ActionKind::Wait, ActionKind::ChangeStance}) {
        s.doing(before, 0.1f);
        s.since_shot_s.reset();
        CHECK(share(s, fires) > 0.9);
        s.since_shot_s = 30.0f;  // давно
        CHECK(share(s, fires) > 0.9);
        s.since_shot_s = 0.1f;
        CHECK(share(s, fires) < 0.1);
    }
}

TEST_CASE("прикрывая, своих не задевает: ни того, кто на линии, ни неопознанного") {
    for (const bool known : {true, false}) {
        CAPTURE(known);
        Situation s = covering();
        Contact own;
        own.id = s.knowledge.next_contact_id++;
        if (known) own.side = Side::Ours;
        own.last_position = {50.5f, 45.0f, 0.0f};
        own.confidence = 1.0f;
        own.last_noticed = s.tick;
        s.knowledge.contacts.push_back(own);
        CHECK_FALSE(fires(s.decide()));
        // И начатую очередь обрывает. Про неопознанного отдельная проверка ниже.
        if (known) {
            s.doing(ActionKind::Shoot, 1.0f, {50.0f, 80.0f, 0.0f});
            const Decision d = s.decide();
            CHECK_FALSE(d.keep_current);
            CHECK_FALSE(fires(d));
        }
        s.knowledge.contacts.back().last_position.x = 60.0f;  // в стороне
        s.activity = {};
        CHECK(fires(s.decide()));
    }
}

TEST_CASE("прикрывает огнём, а на линию вышел неопознанный: начатую очередь обрывает") {
    Situation s = covering();
    Contact own;
    own.id = s.knowledge.next_contact_id++;
    own.last_position = {50.5f, 45.0f, 0.0f};
    own.confidence = 1.0f;
    own.last_noticed = s.tick;
    s.knowledge.contacts.push_back(own);
    s.doing(ActionKind::Shoot, 1.0f, {50.0f, 80.0f, 0.0f});
    const Decision d = s.decide();
    CHECK_FALSE(d.keep_current);
    CHECK_FALSE(fires(d));
}

TEST_CASE("прикрывая, не стреляет туда, где пулю заслоняет") {
    Situation s = covering();
    const Vec3 wall[] = {{50.0f, 79.0f, 0.0f}};
    DecisionInput input = s.input();
    input.blocked_shots = wall;
    CHECK_FALSE(fires(brain().decide(input)));
}

TEST_CASE("прикрывая, последний магазин не тратит") {
    Situation s = covering();
    s.self.loadout.rounds_loaded = 20;
    s.self.loadout.rounds_spare = 10;
    CHECK(s.decide().action.rounds == 0);
    s.self.loadout.rounds_spare = 20;  // сверх последнего ещё есть, но уже бережёт
    s.since_shot_s = 60.0f;
    const Decision d = s.decide();
    if (fires(d)) CHECK(d.action.rounds == 1);
}

TEST_CASE("прикрывая, увидел врага: стреляет прямо в него, даже если командир назвал место неточно") {
    Situation s = covering();
    s.knowledge = {};
    s.enemy(63.0f);
    s.knowledge.contacts[0].stance = Stance::Prone;
    const Decision d = s.decide();
    REQUIRE(fires(d));
    CHECK(d.action.target == s.knowledge.contacts[0].last_position);
    CHECK(d.action.target_stance == Stance::Prone);
}

TEST_CASE("прикрывая, к одному врагу стрелять мешает свой: бьёт по соседнему") {
    Situation s = covering();
    s.enemy(60.0f, false);
    s.knowledge.contacts[1].last_position.x += 12.0f;
    s.knowledge.contacts[0].last_noticed = s.tick - 30;  // первый подавал голос позже
    Contact own;
    own.id = s.knowledge.next_contact_id++;
    own.side = Side::Ours;
    own.last_position = {50.0f, 45.0f, 0.0f};
    own.confidence = 1.0f;
    own.last_noticed = s.tick;
    s.knowledge.contacts.push_back(own);
    const Decision d = s.decide();
    REQUIRE(fires(d));
    CHECK(d.action.target == s.knowledge.contacts[1].last_position);
    CHECK(d.action.rounds > 0);
}

TEST_CASE("прикрывая, с пустым магазином перезаряжается, а не смотрит, даже если уже выглянул") {
    Situation s = covering();
    s.covers.clear();
    s.self.pose.stance = Stance::Prone;
    s.self.loadout.rounds_loaded = 0;
    for (const char* name : {"Мастер", "Сыч", "Кремень", "Спичка", "Лис", "Док", "Якорь", "Малёк"}) {
        CAPTURE(name);
        s.as(name).doing(ActionKind::Peek, 2.0f, {50.0f, 80.0f, 0.0f});
        CHECK(s.decide().action.kind == ActionKind::Reload);
    }
}

TEST_CASE("прикрывая, не стреляет наугад в стороне от того места, куда велено") {
    Situation s = covering();
    s.enemy(30.0f, false);
    s.knowledge.contacts[1].last_position.x += 30.0f;
    for (const char* name : {"Мастер", "Сыч", "Кремень", "Спичка", "Лис", "Док", "Якорь", "Малёк"}) {
        CAPTURE(name);
        s.as(name);
        for (s.seed = 1000; s.seed <= 50000; s.seed += 1000) {
            const Decision d = s.decide();
            if (fires(d)) CHECK(d.action.target == s.order.place);
        }
    }
}

TEST_CASE("командир сказал, где пойдут свои: прикрывая, через их дорогу не стреляет, и ошибку в словах учитывает") {
    Situation s;
    s.in_trench();
    const Vec3 me = s.self.pose.position, there = me + Vec3{0.0f, 80.0f, 0.0f};
    s.order = {OrderKind::Cover, there, 5.0f, RiskLimit::Normal, there};
    const auto through = [&](std::vector<OwnWay> told) {
        s.own_at = std::move(told);
        return share(s, [&](const Decision& d) { return d.action.kind == ActionKind::Shoot && std::abs(d.action.target.x - me.x) < 1.0f; });
    };
    const auto at = [&](float x, float y) { return me + Vec3{x, y, 0.0f}; };
    REQUIRE(through({}) > 0.5);
    CHECK(through({{{7}, at(-20.0f, 40.0f), at(20.0f, 40.0f)}}) == 0.0);           // сейчас в стороне, но пойдёт поперёк
    CHECK(through({{{7}, at(4.0f, 40.0f), at(4.0f, 40.0f), 5.0f}}) == 0.0);        // назвали место в 4 м от линии, а ошибиться могли на 5
    CHECK(through({{{7}, at(20.0f, 40.0f), at(20.0f, 40.0f)}}) > 0.5);             // далеко в стороне
    CHECK(through({{s.self.id, at(0.0f, 5.0f), at(0.0f, 5.0f)}}) > 0.5);           // это он сам
}
