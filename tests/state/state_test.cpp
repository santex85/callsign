// Состояние бойца на настоящих числах и настоящих людях из data/.

#include "callsign/state/state.hpp"

#include <algorithm>
#include <cmath>
#include <functional>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "callsign/data/loader.hpp"
#include "doctest/doctest.h"

using namespace callsign;

namespace {

constexpr int kTicksPerSecond = 20;
// Ниже этого боец, по замыслу, готов выглянуть. Порог выберет часть «решение», здесь он нужен, чтобы мерить время.
constexpr float kReadyToLook = 0.3f;

const std::filesystem::path kData = CALLSIGN_DATA_DIR;

const Catalog& catalog() {
    static const Catalog all = make_data()->load_catalog(kData);
    return all;
}

ParameterTable numbers() { return make_data()->load_parameters(kData / "state" / "numbers.toml"); }

const StatePart& part() {
    static const auto state = make_state(catalog(), numbers());
    return *state;
}

WeaponId weapon(const std::string& name) {
    for (std::uint32_t i = 0; i < catalog().weapons.size(); ++i) {
        if (catalog().weapons[i].name == name) return {i};
    }
    throw std::invalid_argument(name);
}

const std::vector<FighterSpec>& everyone() {
    static const auto all = make_data()->load_fighters(kData / "common" / "fighters.toml", catalog());
    return all;
}

const FighterSpec& person(const std::string& name) {
    return *std::find_if(everyone().begin(), everyone().end(), [&](const FighterSpec& f) { return f.name == name; });
}

Threat threat(CanRespond can_respond, float danger = 0.8f, float confidence = 1.0f) {
    Threat result;
    result.danger = danger;
    result.confidence = confidence;
    result.can_respond = can_respond;
    return result;
}

ActionProgress doing(ActionKind kind) {
    ActionProgress progress;
    progress.action.kind = kind;
    progress.phase = ActionPhase::Running;
    return progress;
}

NearMiss bullet(float distance_m, const char* name = "АК-74") { return {{}, weapon(name), {}, {}, distance_m}; }

Hit hit(BodyRegion region, float severity, float bleeding) { return {{}, weapon("АК-74"), {}, {region, severity, bleeding}}; }

// Один боец во времени. Всё, что на него действует, задаёт проверка.
struct Life {
    Character character;
    FighterState state;
    Knowledge knowledge;
    ActionProgress activity;
    std::uint64_t seed = 1;
    Tick tick = 0;
    Side side = Side::Ours;

    Life() = default;
    explicit Life(const std::string& name) : character(person(name).character), state(person(name).state) {}

    void step(std::vector<EventBody> events = {}) {
        ++tick;
        const Random random = RandomSource(seed, tick).stream(RandomUse::State, FighterId{0});
        state = part().update({{tick, kTicksPerSecond}, random, character, state, knowledge, activity, events, side});
    }
    void run(double seconds) {
        for (auto left = std::llround(seconds * kTicksPerSecond); left > 0; --left) step();
    }
    double until(const std::function<bool(const FighterState&)>& ready, double limit_s) {
        for (Tick i = 0; i < std::llround(limit_s * kTicksPerSecond); ++i) {
            if (ready(state)) return static_cast<double>(i) / kTicksPerSecond;
            step();
        }
        return limit_s;
    }
};

double pinned_s(const std::string& name, std::uint64_t seed, float distance_m) {
    Life life(name);
    life.seed = seed;
    life.step({bullet(distance_m)});
    return life.until([](const FighterState& s) { return s.suppression < kReadyToLook; }, 120.0);
}

struct Shelling {
    double first_minute = 0.0, last_minute = 0.0, mean = 0.0;
    bool broke = false;
    Life life;
};

// Двадцать минут мин каждые 15 секунд в 8-20 м, как в сценарии 4. busy_share: какую часть времени боец занят.
Shelling shelling(Life life, double busy_share, float danger = 0.8f) {
    constexpr int minutes = 20;
    Shelling result;
    life.knowledge.threats = {threat(CanRespond::No, danger)};
    Random where(life.seed, 9);
    const auto ticks = static_cast<Tick>(minutes * 60 * kTicksPerSecond);
    for (Tick i = 0; i < ticks; ++i) {
        life.activity = static_cast<double>(i % 200) < busy_share * 200 ? doing(ActionKind::Peek) : doing(ActionKind::Wait);
        if (i % (15 * kTicksPerSecond) == 0) life.step({bullet(where.between(8.0f, 20.0f), "82-мм миномёт")});
        else life.step();
        const double fear = life.state.fear;
        if (i < 60 * kTicksPerSecond) result.first_minute += fear / (60 * kTicksPerSecond);
        if (i >= ticks - 60 * kTicksPerSecond) result.last_minute += fear / (60 * kTicksPerSecond);
        result.mean += fear / static_cast<double>(ticks);
        result.broke = result.broke || life.state.fear_stage == FearStage::Apathetic;
    }
    result.life = life;
    return result;
}

double mean_of(int count, const std::function<double(std::uint64_t)>& measure) {
    double sum = 0.0;
    for (int i = 1; i <= count; ++i) sum += measure(static_cast<std::uint64_t>(i));
    return sum / count;
}

}  // namespace

TEST_CASE("в тишине собранный боец таким и остаётся") {
    for (const FighterSpec& fighter : everyone()) {
        CAPTURE(fighter.name);
        Life life(fighter.name);
        life.run(600.0);
        CHECK(life.state.suppression == 0.0f);
        CHECK(life.state.fear == 0.0f);
        CHECK(life.state.fear_stage == FearStage::Composed);
        CHECK(life.state.condition == Condition::Active);
    }
}

// --- Подавление ---

TEST_CASE("чем ближе пролёт, тем сильнее прижимает; на расстоянии из источника примерно наполовину") {
    const auto pressed = [](const char* name, float distance_m) {
        return mean_of(200, [&](std::uint64_t seed) {
            Life life;
            life.seed = seed;
            life.step({bullet(distance_m, name)});
            return life.state.suppression / 0.9;  // делим на suppression_step
        });
    };
    CHECK(pressed("ПКМ", 6.0f) == doctest::Approx(0.5).epsilon(0.03));
    CHECK(pressed("ПКМ", 1.0f) == doctest::Approx(0.9).epsilon(0.03));
    CHECK(pressed("АК-74", 2.0f) == doctest::Approx(0.5).epsilon(0.03));
    CHECK(pressed("82-мм миномёт", 72.0f) == doctest::Approx(0.5).epsilon(0.03));
    CHECK(pressed("82-мм миномёт", 28.0f) == doctest::Approx(0.9).epsilon(0.03));
    CHECK(pressed("АК-74", 0.3f) > pressed("АК-74", 1.0f));
}

TEST_CASE("пуля раз в три секунды держит среднего бойца прижатым") {
    Life life;
    for (int i = 0; i < 20; ++i) {
        life.step({bullet(1.0f)});
        life.run(2.95);
        CHECK(life.state.suppression > kReadyToLook);
    }
}

TEST_CASE("после одной пули Мастер прижат 2-15 секунд, Малёк 15-60") {
    for (const float distance_m : {0.3f, 0.9f}) {
        CAPTURE(distance_m);
        const double master = mean_of(50, [&](std::uint64_t seed) { return pinned_s("Мастер", seed, distance_m); });
        const double novice = mean_of(50, [&](std::uint64_t seed) { return pinned_s("Малёк", seed, distance_m); });
        MESSAGE("прижат, с: Мастер " << master << ", Малёк " << novice);
        CHECK(master >= 2.0);
        CHECK(master <= 15.0);
        CHECK(novice >= 15.0);
        CHECK(novice <= 60.0);
        CHECK(novice > 1.5 * master);
    }
}

TEST_CASE("при одинаковом опыте разница остаётся: это характер") {
    Life calm("Мастер"), shy("Малёк");
    shy.state.experience = calm.state.experience;
    for (Life* life : {&calm, &shy}) {
        life->step({bullet(0.5f)});
        life->run(5.0);
    }
    CHECK(shy.state.suppression > 1.3f * calm.state.suppression);
}

TEST_CASE("один взрыв с осколками это одно событие, по ближайшему") {
    Life once, split;
    once.step({bullet(5.0f, "82-мм миномёт")});
    split.step({bullet(30.0f, "82-мм миномёт"), bullet(5.0f, "82-мм миномёт"), bullet(9.0f, "82-мм миномёт")});
    CHECK(split.state.suppression == once.state.suppression);
    CHECK(split.state.fear == once.state.fear);
}

TEST_CASE("раненый взрывом прижат и напуган не меньше того, кого взрыв миновал") {
    Hit wound = hit(BodyRegion::Arm, 0.2f, 0.1f);
    wound.weapon = weapon("82-мм миномёт");
    Life wounded, untouched;
    wounded.step({wound, wound});
    untouched.step({bullet(5.0f, "82-мм миномёт")});
    CHECK(wounded.state.suppression >= untouched.state.suppression);
    CHECK(wounded.state.fear > untouched.state.fear);
}

// --- Страх ---

TEST_CASE("у каждой величины свой темп: подавление секунды, страх минуты, остальное дольше") {
    Life life;
    life.knowledge.threats = {threat(CanRespond::No)};
    for (int i = 0; i < 300; ++i) {
        life.step({bullet(1.0f)});
        life.run(0.95);
    }
    const FighterState scared = life.state;
    REQUIRE(scared.suppression > 0.8f);
    REQUIRE(scared.fear > 0.3f);

    life.knowledge.threats.clear();
    life.run(60.0);
    CHECK(life.state.suppression < 0.05f);
    CHECK(life.state.fear > 0.7f * scared.fear);
    life.run(1800.0);
    CHECK(life.state.fear < 0.05f);
    CHECK(life.state.fear_stage == FearStage::Composed);
    CHECK(life.state.fatigue >= scared.fatigue);
    CHECK(life.state.stress > 0.0f);
}

TEST_CASE("обстрел без ответа пугает сильнее, чем враг, которому можно ответить") {
    for (const FighterSpec& fighter : everyone()) {
        CAPTURE(fighter.name);
        Life helpless(fighter.name), armed(fighter.name);
        helpless.knowledge.threats = {threat(CanRespond::No)};
        armed.knowledge.threats = {threat(CanRespond::Yes)};
        helpless.run(600.0);
        armed.run(600.0);
        CHECK(helpless.state.fear > 1.2f * armed.state.fear);
    }
}

TEST_CASE("долгий обстрел: страх растёт, дело его снижает") {
    for (const FighterSpec& fighter : everyone()) {
        CAPTURE(fighter.name);
        double idle_mean = 0.0, busy_mean = 0.0;
        for (std::uint64_t seed = 1; seed <= 3; ++seed) {
            Life life(fighter.name);
            life.seed = seed;
            const Shelling idle = shelling(life, 0.0), busy = shelling(life, 0.5);
            CHECK(idle.last_minute > idle.first_minute + 0.05);
            CHECK(busy.last_minute > busy.first_minute + 0.05);
            idle_mean += idle.mean / 3;
            busy_mean += busy.mean / 3;
        }
        MESSAGE(fighter.name << ": средний страх без дела " << idle_mean << ", с делом " << busy_mean);
        CHECK(busy_mean < 0.9 * idle_mean);
    }
}

// Долю срывов смотрим при разной опасности: какой она окажется в бою, решает часть «память и угроза».
TEST_CASE("обстрел: срывы редки, и ни у кого исход не известен заранее") {
    constexpr int seeds = 40;
    for (const float danger : {0.8f, 0.9f, 1.0f}) {
        CAPTURE(danger);
        int all = 0;
        std::string each;
        for (const FighterSpec& fighter : everyone()) {
            int idle = 0, busy = 0;
            for (std::uint64_t seed = 1; seed <= seeds; ++seed) {
                Life life(fighter.name);
                life.seed = seed;
                idle += shelling(life, 0.0, danger).broke;
                busy += shelling(life, 0.5, danger).broke;
            }
            each += " " + fighter.name + " " + std::to_string(idle) + "/" + std::to_string(busy);
            all += idle + busy;
            CAPTURE(fighter.name);
            CHECK(idle < seeds);
            CHECK(busy <= idle);
            if (danger > 0.85f && (fighter.name == "Малёк" || fighter.name == "Якорь")) CHECK(idle > 0);
        }
        const double share = all / (2.0 * seeds * static_cast<double>(everyone().size()));
        MESSAGE("опасность " << danger << ", сорвались из " << seeds << " без дела/с делом:" << each << "; всего " << share);
        CHECK(share < 0.25);  // в сценарии 4 допустимо до 0,3
    }
}

TEST_CASE("стихло: за секунду страх не уходит") {
    Shelling after = shelling(Life("Мастер"), 0.0);
    const float before = after.life.state.fear;
    after.life.knowledge.threats.clear();
    after.life.run(1.0);
    CHECK(after.life.state.fear > 0.95f * before);
}

TEST_CASE("сценарий 8: испуганный боец у своего окопа за две секунды не успокаивается и не срывается сразу") {
    for (const FighterSpec& fighter : everyone()) {
        CAPTURE(fighter.name);
        Life life(fighter.name);
        life.state.fear = 0.6f;
        life.state.fear_stage = FearStage::SelfFocused;
        life.run(2.0);
        CHECK(life.state.fear > 0.5f);
        CHECK(life.state.fear_stage == FearStage::SelfFocused);
    }
}

TEST_CASE("ступени: вторая, срыв и возврат с запасом") {
    Life life;
    life.state.fear = 0.52f;
    life.step();
    CHECK(life.state.fear_stage == FearStage::SelfFocused);
    life.state.fear = 0.45f;
    life.step();
    CHECK(life.state.fear_stage == FearStage::SelfFocused);
    life.state.fear = 0.39f;
    life.step();
    CHECK(life.state.fear_stage == FearStage::Composed);
    life.state.fear = 0.9f;
    life.step();
    CHECK(life.state.fear_stage == FearStage::Apathetic);
    life.state.fear = 0.7f;
    life.step();
    CHECK(life.state.fear_stage == FearStage::Apathetic);
    life.state.fear = 0.59f;
    life.step();
    CHECK(life.state.fear_stage == FearStage::SelfFocused);

    Life worn_out;
    worn_out.state.stress = 1.0f;
    worn_out.state.fear = 0.8f;
    worn_out.step();
    CHECK(worn_out.state.fear_stage == FearStage::Apathetic);
}

TEST_CASE("у одного бойца бывает и лучше, и хуже") {
    std::vector<double> fears;
    for (std::uint64_t seed = 1; seed <= 10; ++seed) {
        Life life("Малёк");
        life.seed = seed;
        fears.push_back(shelling(life, 0.5).life.state.fear);
    }
    const auto [low, high] = std::minmax_element(fears.begin(), fears.end());
    CHECK(*high - *low > 0.05);
}

// --- Характер ---

TEST_CASE("каждая из шести черт меняет состояние") {
    struct Case {
        const char* name;
        float Character::*trait;
        std::function<void(Life&)> live;
        std::function<float(const FighterState&)> measure;
        int sign;  // +1: с чертой больше
    };
    const auto shelled = [](Life& life) { life.knowledge.threats = {threat(CanRespond::No)}; life.run(600.0); };
    const auto fear = [](const FighterState& s) { return s.fear; };
    const std::vector<Case> cases{
        {"хладнокровие: меньше страха", &Character::composure, shelled, fear, -1},
        {"хладнокровие: быстрее выглядывает", &Character::composure,
         [](Life& life) { life.step({bullet(0.5f)}); life.run(5.0); }, [](const FighterState& s) { return s.suppression; }, -1},
        {"дисциплина: дольше собран", &Character::discipline, [](Life& life) { life.state.fear = 0.5f; life.step(); },
         [](const FighterState& s) { return static_cast<float>(s.fear_stage); }, -1},
        {"инициатива: бессилие тяжелее", &Character::initiative, shelled, fear, +1},
        {"забота: свои рядом помогают", &Character::care, [&](Life& life) {
             Contact friend_near;
             friend_near.side = Side::Ours;
             friend_near.confidence = 1.0f;
             life.knowledge.contacts = {friend_near};
             shelled(life);
         }, fear, -1},
        {"наблюдательность: сомнительная угроза тревожит", &Character::observation,
         [](Life& life) { life.knowledge.threats = {threat(CanRespond::Yes, 0.8f, 0.3f)}; life.run(600.0); }, fear, +1},
        {"выносливость: медленнее устаёт", &Character::endurance, [](Life& life) { life.run(3600.0); },
         [](const FighterState& s) { return s.fatigue; }, -1},
    };
    for (const Case& each : cases) {
        CAPTURE(each.name);
        Life low, high;
        low.character.*each.trait = 0.0f;
        high.character.*each.trait = 1.0f;
        each.live(low);
        each.live(high);
        const float with = each.measure(high.state), without = each.measure(low.state);
        CHECK((each.sign > 0 ? with > 1.03f * without : without > 1.03f * with));
    }
}

TEST_CASE("опыт, доверие и товарищ рядом уменьшают страх, стресс и усталость увеличивают") {
    const auto fear_after = [](const std::function<void(Life&)>& change) {
        Life life;
        life.knowledge.threats = {threat(CanRespond::No)};
        change(life);
        life.run(600.0);
        return life.state.fear;
    };
    const float usual = fear_after([](Life&) {});
    CHECK(fear_after([](Life& l) { l.state.experience = 1.0f; }) < usual);
    CHECK(fear_after([](Life& l) { l.state.trust_in_commander = 1.0f; }) < usual);
    CHECK(fear_after([](Life& l) { l.state.stress = 1.0f; }) > usual);
    CHECK(fear_after([](Life& l) { l.state.fatigue = 0.8f; }) > usual);
    const auto with_contact = [&](Side side) {
        return fear_after([&](Life& l) {
            Contact contact;
            contact.side = side;
            contact.confidence = 1.0f;
            l.knowledge.contacts = {contact};
        });
    };
    CHECK(with_contact(Side::Ours) < usual);
    CHECK(with_contact(Side::Theirs) == usual);
}

TEST_CASE("убитый и раненый товарищ не успокаивают, как будто рядом никого") {
    const auto fear_near = [](std::vector<Contact> contacts) {
        Life life;
        life.knowledge.threats = {threat(CanRespond::No)};
        life.knowledge.contacts = std::move(contacts);
        life.run(300.0);
        return life.state.fear;
    };
    Contact mate;
    mate.side = Side::Ours;
    mate.confidence = 1.0f;
    const float alone = fear_near({});
    CHECK(fear_near({mate}) < alone);  // не знает, что с ним: считает, что в строю
    mate.condition = Condition::Active;
    CHECK(fear_near({mate}) < alone);
    for (const Condition down : {Condition::Incapacitated, Condition::Dead}) {
        mate.condition = down;
        CHECK(fear_near({mate}) == alone);
    }
}

TEST_CASE("свои это сторона самого бойца, а не всегда наши") {
    const auto fear_near = [](Side side, std::optional<Side> other) {
        Life life;
        life.side = side;
        life.knowledge.threats = {threat(CanRespond::No)};
        Contact contact;
        contact.side = other;
        contact.confidence = 1.0f;
        life.knowledge.contacts = {contact};
        life.run(300.0);
        return life.state.fear;
    };
    for (const auto& [own, enemy] : {std::pair{Side::Ours, Side::Theirs}, std::pair{Side::Theirs, Side::Ours}}) {
        CHECK(fear_near(own, own) < fear_near(own, enemy));
        CHECK(fear_near(own, std::nullopt) == fear_near(own, enemy));  // непонятно чей не успокаивает
    }
    CHECK(fear_near(Side::Theirs, Side::Theirs) == fear_near(Side::Ours, Side::Ours));
    CHECK_THROWS_AS(part().update({{1, kTicksPerSecond}, {1, 1}, {}, {}, {}, {}, {}}), std::invalid_argument);
}

// --- Усталость и стресс ---

TEST_CASE("за сутки без сна уходит четверть сил, за двое почти половина") {
    Life life;
    for (int step = 0; step < 2 * 8640; ++step) {  // только те шаги, на которых копится усталость
        life.tick = static_cast<Tick>(step) * 200 + 199;
        life.step();
        if (step + 1 == 8640) CHECK(life.state.fatigue == doctest::Approx(0.25).epsilon(0.02));
    }
    CHECK(life.state.hours_awake == doctest::Approx(48.0).epsilon(0.001));
    CHECK(life.state.fatigue == doctest::Approx(0.4375).epsilon(0.02));
}

TEST_CASE("пять минут отдыха не восстанавливают, бег утомляет быстрее ожидания") {
    Life tired;
    tired.state.hours_awake = 30.0f;
    tired.state.fatigue = 0.7f;
    tired.run(300.0);
    CHECK(tired.state.fatigue < 0.7f);
    CHECK(tired.state.fatigue > 0.9f * 0.7f);

    Life runner, waiter;
    runner.activity = doing(ActionKind::MoveTo);
    runner.run(600.0);
    waiter.run(600.0);
    CHECK(runner.state.fatigue > 2.0f * waiter.state.fatigue);
}

TEST_CASE("стресс: один бой почти незаметен, спадает днями и только в покое") {
    const Shelling battle = shelling(Life("Док"), 0.0);
    const float before = person("Док").state.stress, after = battle.life.state.stress;
    CHECK(after > before);
    CHECK(after < before + 0.03f);

    const auto days = [](Life life, double count) {
        for (int step = 0; step < static_cast<int>(count * 8640); ++step) {
            life.state.hours_awake = 0.0f;  // высыпается: сон в бою не моделируется
            life.state.fatigue = std::min(life.state.fatigue, 0.2f);
            life.tick = static_cast<Tick>(step) * 200 + 199;
            life.step();
        }
        return life.state.stress;
    };
    Life rested;
    rested.state.stress = 0.8f;
    CHECK(days(rested, 1.0) > 0.7f);
    CHECK(days(rested, 14.0) == doctest::Approx(0.8 / std::exp(1.0)).epsilon(0.03));
    Life afraid = rested;
    afraid.knowledge.threats = {threat(CanRespond::No)};
    afraid.state.fear = 0.5f;
    CHECK(days(afraid, 0.5) >= 0.8f);
}

// --- Раны ---

TEST_CASE("царапина: боец в строю, пугается, и без перевязки за бой не умирает") {
    for (const FighterSpec& fighter : everyone()) {
        CAPTURE(fighter.name);
        Life life(fighter.name);
        life.step({hit(BodyRegion::Arm, 0.15f, 0.15f)});
        REQUIRE(life.state.wounds.size() == 1);
        CHECK(life.state.fear > 0.05f);
        CHECK(life.state.fear_stage != FearStage::Apathetic);
        life.run(2400.0);
        CHECK(life.state.condition == Condition::Active);
        CHECK(life.state.blood_loss > 0.0f);
    }
}

TEST_CASE("перевязка останавливает кровь своей раны, чужой номер ничего не ломает") {
    Life life;
    life.step({hit(BodyRegion::Arm, 0.1f, 0.5f), hit(BodyRegion::Leg, 0.1f, 0.4f)});
    life.step({SelfAid{{}, 1, 0.3f}, SelfAid{{}, 7, 1.0f}});
    CHECK(life.state.wounds[0].bleeding == 0.5f);
    CHECK(life.state.wounds[1].bleeding == doctest::Approx(0.1));
    life.step({SelfAid{{}, 0, 1.0f}, SelfAid{{}, 1, 1.0f}});
    CHECK(life.state.wounds[0].bleeding == 0.0f);
    const float lost = life.state.blood_loss;
    life.run(60.0);
    CHECK(life.state.blood_loss == lost);
}

TEST_CASE("массивное кровотечение: выбывает, затем умирает за 3-5 минут") {
    Life life;
    life.step({hit(BodyRegion::Leg, 0.5f, 1.0f)});
    CHECK(life.state.condition == Condition::Active);
    const double down = life.until([](const FighterState& s) { return s.condition != Condition::Active; }, 600.0);
    CHECK(life.state.condition == Condition::Incapacitated);
    const double dead = down + life.until([](const FighterState& s) { return s.condition == Condition::Dead; }, 600.0);
    CHECK(dead >= 180.0);
    CHECK(dead <= 300.0);
}

TEST_CASE("тяжесть: смертельная, выводящая из строя, накопленная и нулевая") {
    const auto after = [](std::vector<EventBody> events) {
        Life life;
        life.step(std::move(events));
        return life.state;
    };
    CHECK(after({hit(BodyRegion::Head, 1.0f, 1.0f)}).condition == Condition::Dead);
    CHECK(after({hit(BodyRegion::Leg, 1.0f, 0.5f)}).condition == Condition::Incapacitated);
    CHECK(after({hit(BodyRegion::Torso, 0.7f, 0.5f)}).condition == Condition::Incapacitated);
    CHECK(after({hit(BodyRegion::Arm, 0.4f, 0.1f)}).condition == Condition::Active);
    CHECK(after({hit(BodyRegion::Arm, 0.4f, 0.1f), hit(BodyRegion::Leg, 0.4f, 0.1f)}).condition == Condition::Incapacitated);
    const FighterState untouched = after({hit(BodyRegion::Head, 0.0f, 0.0f)});
    CHECK(untouched.condition == Condition::Active);
    CHECK(untouched.wounds.empty());
    CHECK(untouched.suppression > 0.5f);
}

// --- Надёжность ---

TEST_CASE("что бы ни случилось, величины остаются от 0 до 1, и бой повторяется") {
    const auto live = [] {
        Life life("Спичка");
        Random chaos(3, 3);
        for (int i = 0; i < 20000; ++i) {
            std::vector<EventBody> events;
            if (chaos.chance(0.1f)) events.push_back(bullet(chaos.between(0.0f, 10.0f)));
            if (chaos.chance(0.001f)) events.push_back(hit(BodyRegion::Arm, chaos.between(-1.0f, 0.2f), chaos.between(-1.0f, 2.0f)));
            if (chaos.chance(0.01f)) events.push_back(SelfAid{{}, 0, chaos.between(-1.0f, 2.0f)});
            if (chaos.chance(0.01f)) life.knowledge.threats = {threat(CanRespond::No, chaos.between(-1.0f, 3.0f), chaos.between(-1.0f, 3.0f))};
            life.step(events);
            const FighterState& s = life.state;
            for (const float value : {s.suppression, s.fear, s.fatigue, s.stress, s.blood_loss}) REQUIRE((value >= 0.0f && value <= 1.0f));
            for (const Wound& w : s.wounds) REQUIRE((w.severity >= 0.0f && w.severity <= 1.0f && w.bleeding >= 0.0f && w.bleeding <= 1.0f));
        }
        return life.state;
    };
    const FighterState first = live(), second = live();
    CHECK(first.fear == second.fear);
    CHECK(first.suppression == second.suppression);
    CHECK(first.blood_loss == second.blood_loss);
}

TEST_CASE("плохие числа видны сразу, до боя") {
    CHECK_THROWS_AS(make_state(catalog(), ParameterTable{}), std::out_of_range);
    const auto with = [](const char* name, double value) {
        ParameterTable table = numbers();
        table.set(name, {value, value, value});
        return table;
    };
    CHECK_THROWS_AS(make_state(catalog(), with("fear_rise_s", 0.0)), std::invalid_argument);
    CHECK_THROWS_AS(make_state(catalog(), with("fear_composure", 0.5)), std::invalid_argument);
    CHECK_THROWS_AS(make_state(catalog(), with("self_focused_until", 0.6)), std::invalid_argument);
    Catalog silent = catalog();
    silent.weapons[0].numbers = {};
    CHECK_THROWS_AS(make_state(silent, numbers()), std::out_of_range);
    silent.weapons[0].numbers.set("suppression_half_m", {1, 1, 1});
    silent.weapons[0].numbers.set("suppression_strong_m", {1, 1, 1});
    CHECK_THROWS_AS(make_state(silent, numbers()), std::invalid_argument);
}

TEST_CASE("внутри разрешённых диапазонов любое крайнее число годится само по себе") {
    const ParameterTable usual = numbers();
    for (const auto& [name, parameter] : usual.all()) {
        for (const double value : {parameter.min, parameter.max}) {
            CAPTURE(name);
            CAPTURE(value);
            ParameterTable table = numbers();
            Parameter changed = parameter;
            changed.value = value;
            table.set(name, changed);
            CHECK_NOTHROW(make_state(catalog(), table));
        }
    }
}

TEST_CASE("дело отвлекает и тогда, когда под разрывом боец пригнулся") {
    Life life("Мастер");
    life.activity = doing(ActionKind::Peek);
    life.run(300.0);
    CHECK(life.state.occupied > 0.95f);
    life.activity = doing(ActionKind::Wait);
    life.step();
    CHECK(life.state.occupied > 0.9f);
    life.run(600.0);
    CHECK(life.state.occupied < 0.05f);

    // Смотрит 10 секунд из 15, но в миг разрыва всегда внизу. Второй всё время внизу.
    const auto mean_fear = [](bool has_job) {
        double sum = 0.0;
        for (std::uint64_t seed = 1; seed <= 3; ++seed) {
            Life l("Мастер");
            l.seed = seed;
            l.knowledge.threats = {threat(CanRespond::No, 0.8f)};
            constexpr int cycle = 15 * kTicksPerSecond, ticks = 1200 * kTicksPerSecond;
            for (int i = 0; i < ticks; ++i) {
                const bool looks = has_job && i % cycle >= 3 * kTicksPerSecond && i % cycle < 13 * kTicksPerSecond;
                l.activity = looks ? doing(ActionKind::Peek) : doing(ActionKind::Wait);
                if (i % cycle == 0) l.step({bullet(12.0f, "82-мм миномёт")});
                else l.step();
                sum += l.state.fear / (3.0 * ticks);
            }
        }
        return sum;
    };
    CHECK(mean_fear(true) < 0.9 * mean_fear(false));
}

namespace {
const StatePart& living() {
    static const auto state = make_state(catalog(), numbers(), make_data()->load_parameters(kData / "state" / "influences.toml"));
    return *state;
}

FighterState after(const Character& born, float experience, std::vector<EventBody> events, double seconds) {
    FighterState state;
    state.experience = experience;
    const Knowledge knowledge;
    for (Tick tick = 1; tick <= 1 + std::llround(seconds * kTicksPerSecond); ++tick) {
        const Random random = RandomSource(1, tick).stream(RandomUse::State, FighterId{0});
        state = living().update({{tick, kTicksPerSecond}, random, born, state, knowledge, {}, events, Side::Ours});
        events.clear();
    }
    return state;
}
}  // namespace

TEST_CASE("пережитое меняет качества на время, новичка сильнее, а след остаётся") {
    const Character born;
    const LivedThrough fell{{}, MomentKind::FriendFell};
    const auto composure = [&](float experience, double seconds) { return living().now(born, after(born, experience, {fell}, seconds)).composure; };
    CHECK(composure(0.0f, 1) < composure(1.0f, 1));
    CHECK(composure(1.0f, 1) < born.composure);
    CHECK(composure(0.0f, 1) < composure(0.0f, 600));
    const FighterState later = after(born, 0.5f, {fell}, 1800);
    CHECK(living().now(born, later).composure == doctest::Approx(born.composure).epsilon(0.01));
    REQUIRE(later.influences.size() == 1);
    CHECK(later.influences[0].times == 1);
}

TEST_CASE("удача прибавляет смелости, а голос командира действует в обе стороны и последний важнее") {
    const Character born;
    CHECK(living().now(born, after(born, 0.5f, {LivedThrough{{}, MomentKind::TookPlace}}, 1)).initiative > born.initiative);
    OrderGiven calm, afraid;
    calm.calm = 1.0f;
    afraid.calm = -1.0f;
    CHECK(living().now(born, after(born, 0.5f, {afraid, calm}, 1)).composure > born.composure);
    CHECK(living().now(born, after(born, 0.5f, {calm, afraid}, 1)).composure < born.composure);
    CHECK(living().now(born, FighterState{}).composure == born.composure);
}

TEST_CASE("упал товарищ: страшно всем, новичку сильнее") {
    const LivedThrough fell{{}, MomentKind::FriendFell};
    const auto fear = [&](float experience) { return after({}, experience, {fell}, 1).fear; };
    CHECK(fear(1.0f) > 0.0f);
    CHECK(fear(0.0f) > 1.5f * fear(1.0f));
}

TEST_CASE("после боя впечатление проходит, а след остаётся и копится: пережитое не повторяется с нуля") {
    const Character born;
    const LivedThrough took{{}, MomentKind::TookPlace}, fell{{}, MomentKind::FriendFell};
    FighterState begun;
    begun.fatigue = 0.1f;
    FighterState ended = after(born, 0.5f, {took}, 60);
    ended.wounds = {{}};
    ended.stress = 0.3f;
    const FighterState second = living().after_battle(born, begun, ended);
    const float shift = living().now(born, second).initiative - born.initiative;
    CHECK(shift > 0.0f);
    CHECK(shift < 0.5f * (living().now(born, ended).initiative - born.initiative));
    CHECK(second.experience > ended.experience);
    CHECK(second.stress == ended.stress);
    CHECK(second.fatigue == begun.fatigue);
    CHECK(second.wounds.empty());
    CHECK(second.fear == 0.0f);

    FighterState again = second;
    again.influences.front().times = 1;
    CHECK(living().now(born, living().after_battle(born, begun, again)).initiative - born.initiative > shift);
    CHECK(living().now(born, living().after_battle(born, begun, after(born, 0.5f, {fell}, 60))).composure < born.composure);
    // Ничего не пережил: вышел таким же.
    CHECK(living().after_battle(born, begun, begun).experience == begun.experience);
}

TEST_CASE("был под огнём: после боя уже не такой новичок") {
    const FighterState begun = after({}, 0.0f, {}, 1), shot_at = after({}, 0.0f, {bullet(1.0f)}, 1);
    CHECK(living().after_battle({}, begun, begun).experience == 0.0f);
    CHECK(living().after_battle({}, begun, shot_at).experience > 0.0f);
    CHECK_FALSE(living().after_battle({}, begun, shot_at).under_fire);
}

TEST_CASE("доверие к командиру меняет то, что вышло из его приказов, и оно остаётся после боя") {
    const auto trust = [](MomentKind kind) { return after({}, 0.5f, {LivedThrough{{}, kind}}, 1).trust_in_commander; };
    const float before = FighterState{}.trust_in_commander;
    CHECK(trust(MomentKind::TookPlace) > before);
    CHECK(trust(MomentKind::BoundWorked) > before);
    CHECK(trust(MomentKind::WayFailed) < before);
    CHECK(trust(MomentKind::FriendFell) < before);

    const FighterState failed = after({}, 0.5f, {LivedThrough{{}, MomentKind::WayFailed}}, 600);
    CHECK(failed.trust_in_commander == doctest::Approx(trust(MomentKind::WayFailed)));  // само не проходит
    CHECK(living().after_battle({}, {}, failed).trust_in_commander == failed.trust_in_commander);

    FighterState last = failed;  // сколько бы ни подвели, ниже нуля не бывает
    for (int i = 0; i < 50; ++i) {
        const Knowledge knowledge;
        const std::vector<EventBody> events{LivedThrough{{}, MomentKind::WayFailed}};
        last = living().update({{i + 1, kTicksPerSecond}, RandomSource(1, i + 1).stream(RandomUse::State, FighterId{0}), {}, last, knowledge, {}, events, Side::Ours});
        CHECK(last.trust_in_commander >= 0.0f);
    }
}

TEST_CASE("кто верит командиру и не боится, берётся за приказ раньше") {
    const auto heed = [](float trust, float fear) {
        FighterState state;
        state.trust_in_commander = trust;
        state.fear = fear;
        return living().heed_s({}, state);
    };
    CHECK(heed(1.0f, 0.0f) < heed(0.5f, 0.0f));
    CHECK(heed(0.5f, 0.0f) < heed(0.0f, 0.0f));
    CHECK(heed(0.5f, 0.0f) < heed(0.5f, 0.8f));
    CHECK(std::isfinite(heed(0.0f, 1.0f)));
}
