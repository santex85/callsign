#include "callsign/knowledge/knowledge.hpp"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <map>
#include <stdexcept>
#include <utility>
#include <vector>

#include "../support/catalog.hpp"
#include "callsign/ballistics/stub.hpp"
#include "callsign/contracts/digest.hpp"
#include "callsign/data/loader.hpp"
#include "callsign/decision/stub.hpp"
#include "callsign/journal/stub.hpp"
#include "callsign/loop/battle.hpp"
#include "callsign/navigation/stub.hpp"
#include "callsign/state/stub.hpp"
#include "callsign/terrain/stub.hpp"
#include "doctest/doctest.h"

using namespace callsign;

namespace {

const std::filesystem::path data_dir = CALLSIGN_DATA_DIR;
constexpr int tps = 20;

using support::catalog;
const ParameterTable& numbers() {
    static const ParameterTable loaded = make_data()->load_parameters(data_dir / "knowledge/numbers.toml");
    return loaded;
}
ThreatTypeId threat_id(const char* name, const Catalog& from = catalog()) {
    for (std::uint32_t i = 0; i < from.threats.size(); ++i) {
        if (from.threats[i].name == name) return {i};
    }
    throw std::out_of_range(name);
}
WeaponId weapon_id(const char* name) { return support::weapon(name); }

std::uint64_t fingerprint(const Knowledge& known) {
    Digest d;
    d.all(known);
    return d.value();
}

// Одна голова без мира: ощущения подаём сами.
struct Head {
    std::unique_ptr<KnowledgePart> part = make_knowledge(catalog(), numbers());
    Knowledge known;
    Pose pose;
    Character character;
    FighterState state;
    Side side = Side::Ours;
    Tick tick = 0;
    bool sharp = false;

    void feel(std::vector<Percept> percepts) {
        ++tick;
        KnowledgeResult result = part->update({{tick, tps}, {1, 1}, pose, character, state, known, percepts, side});
        known = std::move(result.knowledge);
        sharp = result.sharp_danger;
    }
    void wait(double seconds) {
        for (int i = 0; i < static_cast<int>(seconds * tps); ++i) feel({});
    }
    std::vector<Threat> threats(const char* name) const {
        std::vector<Threat> found;
        for (const Threat& threat : known.threats) {
            if (threat.type == threat_id(name)) found.push_back(threat);
        }
        return found;
    }
};

SeenFighter enemy(std::uint32_t id, Vec3 place, float error = 1.0f) {
    SeenFighter seen;
    seen.subject = FighterId{id};
    seen.side = Side::Theirs;
    seen.position = place;
    seen.position_error_m = error;
    seen.condition = Condition::Active;
    return seen;
}
SeenFighter flash(std::uint32_t id, Vec3 place, float error) {
    SeenFighter seen = enemy(id, place, error);
    seen.side.reset();
    seen.firing = true;
    return seen;
}
HeardSound sound(SoundKind kind, Vec3 direction, std::optional<float> distance, float error = 0.5f) { return {kind, direction, error, distance}; }
FeltDanger bullet(Vec3 from, float distance, float error = 0.5f) { return {weapon_id("АК-74"), from, error, distance}; }

constexpr Vec3 north{0.0f, 1.0f, 0.0f}, south{0.0f, -1.0f, 0.0f}, east{1.0f, 0.0f, 0.0f};
constexpr const char* shooter = "Стрелок";
constexpr const char* mines = "Мины и артиллерия";
constexpr const char* flare = "Осветительная мина";

float degrees_between(Vec3 a, Vec3 b) { return std::acos(std::clamp(dot(a, b) / (length(a) * length(b)), -1.0f, 1.0f)) * 57.29578f; }

}  // namespace

TEST_CASE("уверенность падает со временем, место становится неточным, но враг не забыт сразу") {
    Head head;
    head.feel({enemy(7, {0, 40, 0})});
    REQUIRE(head.known.contacts.size() == 1);
    CHECK(head.known.contacts[0].confidence == doctest::Approx(1.0));
    float last = 1.0f, error = 1.0f;
    std::map<int, float> at;
    for (int second = 1; second <= 300; ++second) {
        head.wait(1.0);
        REQUIRE(head.known.contacts.size() == 1);
        const Contact& contact = head.known.contacts[0];
        CHECK(contact.confidence < last);
        CHECK(contact.position_error_m >= error);
        last = contact.confidence;
        error = contact.position_error_m;
        at[second] = last;
    }
    // Числа, принятые для сценария 5: через минуту 30–70%, через пять не больше 25%.
    CHECK(at[60] > 0.3f);
    CHECK(at[60] < 0.7f);
    CHECK(at[300] <= 0.25f);
    CHECK(head.known.contacts[0].last_position == Vec3{0, 40, 0});
    CHECK(error > 10.0f);
    head.wait(1200.0);
    CHECK(head.known.contacts.empty());
    CHECK(head.known.threats.empty());
}

TEST_CASE("уверенность не зависит от того, сколько шагов в секунде") {
    const auto after_minute = [](int rate) {
        const auto part = make_knowledge(catalog(), numbers());
        Knowledge known;
        std::vector<Percept> percepts{enemy(7, {0, 40, 0})};
        for (Tick tick = 1; tick <= 60 * rate + 1; ++tick) {
            known = part->update({{tick, rate}, {1, 1}, {}, {}, {}, known, percepts, Side::Ours}).knowledge;
            percepts.clear();
        }
        return known.contacts.at(0).confidence;
    };
    CHECK(after_minute(20) == doctest::Approx(0.5).epsilon(0.01));
    CHECK(after_minute(7) == doctest::Approx(0.5).epsilon(0.01));
}

TEST_CASE("без событий память между пересмотрами не меняется ни на бит") {
    Head head;
    head.feel({enemy(7, {0, 40, 0}), sound(SoundKind::Shot, south, 60.0f), bullet(east, 1.0f)});
    int changes = 0;
    for (int i = 0; i < 20 * tps; ++i) {
        const auto before = fingerprint(head.known);
        head.feel({});
        changes += fingerprint(head.known) != before ? 1 : 0;
    }
    // Раз в секунду пересматриваются люди и раз в секунду угрозы без человека.
    CHECK(changes <= 41);
    CHECK(changes > 0);
}

TEST_CASE("боец идёт: направление на угрозу меняется, но не каждый шаг и не сильно отстаёт") {
    Head head;
    head.feel({enemy(7, {0, 40, 0})});
    int changes = 0;
    for (int i = 0; i < 10 * tps; ++i) {
        const auto before = head.known.threats.at(0).direction;
        head.pose.position.x += 0.1f;
        head.feel({});
        changes += head.known.threats.at(0).direction == before ? 0 : 1;
        CHECK(degrees_between(head.known.threats[0].direction, Vec3{0, 40, 0} - head.pose.position) < 2.1f);
    }
    CHECK(changes > 5);
    CHECK(changes < 50);
}

TEST_CASE("полный список угроз: вернувшаяся в него не новость") {
    Head head;
    std::vector<Percept> line;
    for (std::uint32_t i = 0; i < 12; ++i) line.push_back(enemy(i, {static_cast<float>(i) * 10.0f - 55.0f, 60, 0}));
    head.feel(line);
    CHECK(head.sharp);
    for (int i = 0; i < 20; ++i) {
        head.pose.position.x = i % 2 == 0 ? 30.0f : -30.0f;  // ближние всё время меняются
        head.feel({});
        CHECK_FALSE(head.sharp);
    }
}

TEST_CASE("снова увидел: уверен опять, номер в памяти прежний, место новое") {
    Head head;
    head.feel({enemy(7, {0, 40, 0})});
    const auto id = head.known.contacts[0].id;
    head.wait(60.0);
    head.feel({enemy(7, {-30, 40, 0})});
    REQUIRE(head.known.contacts.size() == 1);
    CHECK(head.known.contacts[0].id == id);
    CHECK(head.known.contacts[0].confidence == doctest::Approx(1.0));
    CHECK(head.known.contacts[0].last_position == Vec3{-30, 40, 0});
    CHECK(head.sharp);  // удивлён: о нём уже почти забыл
    head.feel({enemy(7, {-30, 40.1f, 0})});
    CHECK_FALSE(head.sharp);  // а тот, кто на глазах, не новость
}

TEST_CASE("состояние: пусто, если не понял; убитый не оживает и не угрожает") {
    Head head;
    SeenFighter seen = enemy(7, {0, 40, 0});
    head.feel({seen});
    CHECK(head.known.contacts[0].condition == Condition::Active);
    seen.condition.reset();
    head.feel({seen});
    CHECK_FALSE(head.known.contacts[0].condition.has_value());
    CHECK(head.known.threats.size() == 1);  // залёг или убит, непонятно: всё ещё опасен
    seen.condition = Condition::Dead;
    head.feel({seen});
    CHECK(head.known.threats.empty());
    seen.condition.reset();
    head.feel({seen});
    CHECK(head.known.contacts[0].condition == Condition::Dead);
    const float error = head.known.contacts[0].position_error_m;
    head.wait(30.0);
    CHECK(head.known.contacts[0].position_error_m == error);  // никуда не уйдёт
    // Выстрел с того же места убитому не припишут.
    head.feel({sound(SoundKind::Shot, north, 40.0f)});
    CHECK(head.known.contacts.size() == 2);
}

TEST_CASE("поза: какой её видел в последний раз; звук и вспышка её не меняют") {
    Head head;
    SeenFighter seen = enemy(7, {0, 40, 0});
    seen.stance = Stance::Standing;
    head.feel({seen});
    CHECK(head.known.contacts.at(0).stance == Stance::Standing);
    seen.stance = Stance::Prone;
    head.feel({seen});
    CHECK(head.known.contacts[0].stance == Stance::Prone);
    SeenFighter shot = flash(7, {0, 41, 0}, 12.0f);
    shot.subject.reset();
    shot.stance.reset();
    head.feel({shot, sound(SoundKind::Shot, north, 40.0f)});
    head.wait(30.0);
    REQUIRE(head.known.contacts.size() == 1);
    CHECK(head.known.contacts[0].stance == Stance::Prone);

    Head listener;
    listener.feel({sound(SoundKind::Footsteps, north, 20.0f, 0.06f)});
    CHECK_FALSE(listener.known.contacts.at(0).stance.has_value());
    seen.position = {0, 21, 0};
    listener.feel({seen});  // а теперь и увидел
    REQUIRE(listener.known.contacts.size() == 1);
    CHECK(listener.known.contacts[0].stance == Stance::Prone);
}

TEST_CASE("выстрел на слух: кто-то там, неточно, неизвестно чей") {
    Head head;
    head.pose.position = {10, 10, 0.5f};
    head.feel({sound(SoundKind::Shot, {0.0f, 0.8f, 0.6f}, 50.0f)});
    REQUIRE(head.known.contacts.size() == 1);
    const Contact& contact = head.known.contacts[0];
    CHECK_FALSE(contact.subject.has_value());
    CHECK_FALSE(contact.side.has_value());
    CHECK(contact.confidence < 1.0f);
    CHECK(contact.position_error_m > 20.0f);
    CHECK(contact.last_position.z == doctest::Approx(0.5));  // высоту на слух не понять
    CHECK(head.threats(shooter).size() == 1);
}

TEST_CASE("сколько ни повторяй звук, точнее он не станет") {
    Head head;
    Random random(3, 3);
    float smallest = 1000.0f;
    for (int i = 0; i < 200; ++i) {
        const float turn = random.between(-0.6f, 0.6f);
        head.feel({sound(SoundKind::Shot, {std::sin(turn), std::cos(turn), 0.0f}, random.between(50.0f, 90.0f))});
        head.wait(0.5);
        for (const Contact& contact : head.known.contacts) smallest = std::min(smallest, contact.position_error_m);
    }
    CHECK(smallest >= 50.0f * std::hypot(0.5f, 0.3f) * 0.999f);
    CHECK(head.known.contacts.size() <= 2);  // один стрелок не превратился в толпу
}

TEST_CASE("услышал, потом увидел там же: это один человек") {
    Head head;
    head.feel({sound(SoundKind::Footsteps, north, 20.0f, 0.06f)});
    const auto id = head.known.contacts.at(0).id;
    head.wait(1.0);
    head.feel({enemy(7, {1, 22, 0})});
    REQUIRE(head.known.contacts.size() == 1);
    CHECK(head.known.contacts[0].id == id);
    CHECK(head.known.contacts[0].subject == FighterId{7});
    CHECK(head.known.contacts[0].side == Side::Theirs);
}

TEST_CASE("вспышка не выдаёт, что пропавший враг теперь в другом месте") {
    Head head;
    head.feel({enemy(7, {0, 40, 0})});
    head.wait(5.0);
    head.feel({flash(7, {80, 10, 0}, 5.0f)});
    REQUIRE(head.known.contacts.size() == 2);
    CHECK(head.known.contacts[0].subject == FighterId{7});
    CHECK(head.known.contacts[0].last_position == Vec3{0, 40, 0});
    CHECK_FALSE(head.known.contacts[1].subject.has_value());
    CHECK_FALSE(head.known.contacts[1].side.has_value());
    // А вспышку там, где его помнит, считает его вспышкой.
    Head other;
    other.feel({enemy(7, {0, 40, 0})});
    other.wait(5.0);
    other.feel({flash(7, {2, 42, 0}, 12.0f)});
    REQUIRE(other.known.contacts.size() == 1);
    CHECK(other.known.contacts[0].side == Side::Theirs);
    CHECK(other.known.contacts[0].last_position == Vec3{0, 40, 0});  // на глаз было точнее
}

TEST_CASE("вспышка без имени: приписана тому, кого боец там помнит, увиденным он от этого не становится") {
    Head head;
    head.feel({enemy(7, {0, 40, 0})});
    head.wait(5.0);
    SeenFighter seen = flash(7, {2, 42, 0}, 12.0f);
    seen.subject.reset();
    head.feel({seen});
    REQUIRE(head.known.contacts.size() == 1);
    CHECK(head.known.contacts[0].subject == FighterId{7});
    CHECK(head.known.contacts[0].last_noticed == 1);
    seen.position = {80, 10, 0};
    head.feel({seen});
    REQUIRE(head.known.contacts.size() == 2);
    CHECK_FALSE(head.known.contacts[1].subject.has_value());
}

TEST_CASE("боец ошибается: чужой выстрел приписан тому, о ком он помнит, ложные шаги становятся человеком") {
    Head head;
    head.feel({enemy(7, {0, 40, 0})});
    head.wait(60.0);
    const float before = head.known.contacts[0].confidence;
    // Стрелял другой, в тридцати метрах правее, а врага 7 там уже нет. Узнать это бойцу неоткуда.
    head.feel({sound(SoundKind::Shot, {0.6f, 0.8f, 0.0f}, 45.0f)});
    REQUIRE(head.known.contacts.size() == 1);
    CHECK(head.known.contacts[0].subject == FighterId{7});
    CHECK(head.known.contacts[0].confidence > before);
    CHECK(head.known.contacts[0].last_noticed == 1);  // услышал, но не увидел

    Head sleepless;
    sleepless.feel({sound(SoundKind::Footsteps, east, 12.0f, 0.06f)});
    CHECK(sleepless.known.contacts.size() == 1);
    CHECK(sleepless.threats(shooter).size() == 1);
}

TEST_CASE("пуля из ниоткуда: угроза есть, места стрелка нет") {
    Head head;
    head.feel({bullet({0.0f, 0.8f, 0.6f}, 0.5f)});
    CHECK(head.known.contacts.empty());
    const auto found = head.threats(shooter);
    REQUIRE(found.size() == 1);
    CHECK_FALSE(found[0].source.has_value());
    CHECK(found[0].direction_error_rad == doctest::Approx(0.5));
    CHECK(length(found[0].direction) == doctest::Approx(1.0));
    CHECK(found[0].danger > 0.9f);
    CHECK(found[0].can_respond == CanRespond::Yes);
    CHECK(found[0].saved_by == catalog().threats[found[0].type.value].saved_by);
    CHECK(head.sharp);
    head.wait(15.0);
    CHECK(head.threats(shooter).at(0).confidence < 0.6f);
    CHECK(head.threats(shooter).at(0).danger == found[0].danger);  // уверенность в опасность не входит
    head.wait(120.0);
    CHECK(head.known.threats.empty());
}

TEST_CASE("одна пуля, щелчки на соседних шагах с разных сторон: стрелок один") {
    for (const Vec3 after : {north, south, east}) {
        Head head;
        head.feel({sound(SoundKind::BulletCrack, east, std::nullopt, 0.8f)});
        CHECK(head.known.threats.empty());  // чья пуля и откуда, по щелчку не понять
        head.feel({bullet(north, 0.5f), sound(SoundKind::BulletCrack, north, std::nullopt, 0.8f)});
        head.feel({sound(SoundKind::BulletCrack, after, std::nullopt, 0.8f)});
        REQUIRE(head.threats(shooter).size() == 1);
        CHECK(head.known.threats[0].direction == north);
    }
}

TEST_CASE("пуля своего, который стреляет из-за спины, врага не создаёт") {
    SeenFighter friendly = enemy(3, {0, -8, 0});
    friendly.side = Side::Ours;
    Head head;
    head.feel({friendly});
    head.wait(3.0);
    head.feel({bullet(south, 1.0f), sound(SoundKind::BulletCrack, south, std::nullopt, 0.8f), sound(SoundKind::Shot, {0.3f, -0.95f, 0.0f}, 11.0f, 0.6f)});
    head.feel({sound(SoundKind::BulletCrack, north, std::nullopt, 0.8f)});
    CHECK(head.known.threats.empty());
    CHECK(head.known.contacts.size() == 1);

    // Свой молчит: стрелял кто-то за ним.
    Head silent;
    silent.feel({friendly});
    silent.feel({bullet(south, 1.0f)});
    CHECK(silent.threats(shooter).size() == 1);
    // Выстрел далеко за спиной своего это не его выстрел.
    Head behind;
    behind.feel({friendly});
    behind.feel({sound(SoundKind::Shot, south, 40.0f, 0.6f), bullet(south, 1.0f)});
    CHECK(behind.known.contacts.size() == 2);
    CHECK(behind.threats(shooter).size() == 1);
}

TEST_CASE("опасность пули, пролетевшей в трёх метрах, вдвое меньше, чем вплотную") {
    Head close, far;
    close.feel({bullet(north, 0.0f)});
    far.feel({bullet(north, 3.0f)});
    CHECK(far.known.threats.at(0).danger == doctest::Approx(close.known.threats.at(0).danger / 2));
}

TEST_CASE("пуля со стороны известного врага делает опаснее его, а не заводит второго") {
    Head head;
    head.feel({enemy(7, {0, 60, 0})});
    const float calm = head.threats(shooter).at(0).danger;
    head.wait(3.0);
    head.feel({bullet({0.3f, 0.95f, 0.0f}, 0.5f)});
    REQUIRE(head.threats(shooter).size() == 1);
    CHECK(head.known.threats[0].danger > calm + 0.2f);
    CHECK(head.known.threats[0].source == Vec3{0, 60, 0});
    head.wait(120.0);
    CHECK(head.known.threats.at(0).danger == doctest::Approx(calm).epsilon(0.02));  // стрелять перестал
    // Пуля с другой стороны это кто-то ещё.
    head.feel({bullet(south, 0.5f)});
    CHECK(head.threats(shooter).size() == 2);
}

TEST_CASE("помнит, с каких пор враг лежит без движения; выстрел или движение это сбрасывает") {
    Head head;
    SeenFighter seen = enemy(7, {0, 60, 0});
    head.feel({seen});
    REQUIRE(head.known.contacts.size() == 1);
    CHECK_FALSE(head.known.contacts[0].still_since.has_value());
    seen.condition.reset();  // залёг, жив ли, не понять
    head.feel({seen});
    const Tick since = head.tick;
    CHECK(head.known.contacts[0].still_since == since);
    head.wait(3.0);
    head.feel({seen});
    CHECK(head.known.contacts[0].still_since == since);  // счёт идёт с начала
    head.feel({sound(SoundKind::Shot, north, 60.0f)});
    CHECK_FALSE(head.known.contacts[0].still_since.has_value());
    head.feel({seen});
    CHECK(head.known.contacts[0].still_since == head.tick);
    seen.condition = Condition::Active;
    head.feel({seen});
    CHECK_FALSE(head.known.contacts[0].still_since.has_value());
}

TEST_CASE("помнит, с чьей стороны пуля прошла вплотную; чужой выстрел сам по себе этого не значит") {
    Head head;
    head.feel({sound(SoundKind::Shot, north, 40.0f)});
    REQUIRE(head.known.contacts.size() == 1);
    CHECK_FALSE(head.known.contacts[0].fired_at_me.has_value());  // стрелял, но в кого, неизвестно
    head.wait(1.0);
    head.feel({bullet(north, 0.5f)});
    REQUIRE(head.known.contacts.size() == 1);
    const Tick when = head.tick;
    CHECK(head.known.contacts[0].fired_at_me == when);
    head.wait(5.0);
    CHECK(head.known.contacts[0].fired_at_me == when);
    head.feel({enemy(7, {0, 41, 0})});  // увидел его: это тот же человек
    REQUIRE(head.known.contacts.size() == 1);
    CHECK(head.known.contacts[0].subject == FighterId{7});
    CHECK(head.known.contacts[0].fired_at_me == when);

    // Потерял врага из виду, услышал кого-то на новом месте, получил оттуда пулю и узнал в нём того же врага.
    Head lost;
    lost.feel({enemy(7, {0, 40, 0})});
    lost.wait(5.0);
    lost.feel({sound(SoundKind::Shot, east, 40.0f, 0.1f)});
    REQUIRE(lost.known.contacts.size() == 2);
    lost.feel({bullet(east, 0.5f, 0.1f)});
    const Tick fired = lost.tick;
    lost.feel({enemy(7, {40, 0, 0})});
    REQUIRE(lost.known.contacts.size() == 1);
    CHECK(lost.known.contacts[0].fired_at_me == fired);
}

TEST_CASE("сначала пуля из ниоткуда, потом стрелок замечен: угроза одна") {
    Head head;
    head.feel({bullet(north, 0.5f)});
    head.wait(1.0);
    head.feel({enemy(7, {3, 50, 0})});
    REQUIRE(head.threats(shooter).size() == 1);
    CHECK(head.known.threats[0].source == Vec3{3, 50, 0});
    CHECK(head.known.threats[0].danger > 0.7f);
}

TEST_CASE("стрелок найден позже: вера в пулю уже упала, а опасность от этого не меньше") {
    Head head;
    head.feel({bullet(north, 0.5f)});
    const float danger = head.known.threats.at(0).danger;
    head.wait(15.0);
    CHECK(head.known.threats.at(0).confidence < 0.6f);
    head.feel({enemy(7, {3, 50, 0})});
    REQUIRE(head.threats(shooter).size() == 1);
    CHECK(head.known.threats[0].danger == doctest::Approx(danger));
}

TEST_CASE("после звука знакомый враг забывается так же, как тот, кого только слышали") {
    Head known, unknown;
    known.feel({enemy(7, {0, 40, 0})});
    unknown.feel({});
    for (Head* head : {&known, &unknown}) {
        head->wait(300.0);
        head->feel({sound(SoundKind::Shot, north, 40.0f)});
        head->wait(300.0);
        REQUIRE(head->known.contacts.size() == 1);
    }
    CHECK(known.known.contacts[0].confidence == doctest::Approx(unknown.known.contacts[0].confidence).epsilon(0.02));
    CHECK(known.known.contacts[0].confidence < 0.2f);
}

TEST_CASE("подлёт мины: думать сразу; сколько осталось, знает только обстрелянный") {
    Head veteran, novice;
    veteran.state.experience = 1.0f;
    novice.state.experience = 0.0f;
    for (Head* head : {&veteran, &novice}) {
        head->feel({sound(SoundKind::Incoming, {0.0f, 0.6f, 0.8f}, std::nullopt)});
        CHECK(head->sharp);
        REQUIRE(head->threats(mines).size() == 1);
        CHECK(head->known.threats[0].can_respond == CanRespond::No);
        CHECK(head->known.contacts.empty());
    }
    CHECK_FALSE(novice.known.threats[0].time_to_react_s.has_value());
    const float warning = static_cast<float>(catalog().threats[threat_id(mines).value].numbers.at("warning_time_s").value);
    CHECK(veteran.known.threats[0].time_to_react_s == warning);
    veteran.wait(warning / 2);
    CHECK(veteran.known.threats[0].time_to_react_s.value() == doctest::Approx(warning / 2));
    veteran.wait(warning);
    CHECK_FALSE(veteran.known.threats[0].time_to_react_s.has_value());
    veteran.feel({sound(SoundKind::Explosion, north, 20.0f, 0.2f)});
    CHECK(veteran.threats(mines).size() == 1);
    CHECK_FALSE(veteran.known.threats[0].source.has_value());  // воронка это не миномёт
}

TEST_CASE("осколок это мины, а не стрелок") {
    Head head;
    FeltDanger felt = bullet(north, 1.0f);
    felt.weapon = weapon_id("82-мм миномёт");
    head.feel({felt});
    CHECK(head.threats(mines).size() == 1);
    CHECK(head.threats(shooter).empty());
}

TEST_CASE("осветительная мина: слабая угроза, думать один раз, пока горит память не дёргается") {
    Head head;
    head.feel({SeenFlare{{0.0f, 0.3f, 0.95f}, 0.0f}});
    REQUIRE(head.threats(flare).size() == 1);
    CHECK(head.sharp);
    const auto before = fingerprint(head.known);
    for (int i = 1; i < 10; ++i) {
        head.feel({SeenFlare{{0.0f, 0.3f, 0.95f - 0.001f * static_cast<float>(i)}, 0.05f * static_cast<float>(i)}});
        CHECK_FALSE(head.sharp);
        CHECK(fingerprint(head.known) == before);
    }
    head.wait(15.0);
    CHECK(head.known.threats.empty());
}

TEST_CASE("свой это не угроза, а непонятный нервному страшнее") {
    Head head;
    SeenFighter seen = enemy(3, {0, 10, 0});
    seen.side = Side::Ours;
    head.feel({seen});
    CHECK(head.known.contacts.size() == 1);
    CHECK(head.known.threats.empty());

    Head calm, nervous;
    calm.character.composure = 1.0f;
    nervous.character.composure = 0.0f;
    for (Head* each : {&calm, &nervous}) each->feel({sound(SoundKind::Footsteps, north, 15.0f, 0.06f)});
    CHECK(nervous.known.threats.at(0).danger > calm.known.threats.at(0).danger);
}

TEST_CASE("боец другой стороны считает врагами наших; не сказали сторону: ошибка") {
    Head head;
    head.side = Side::Theirs;
    SeenFighter ours = enemy(3, {0, 10, 0});
    ours.side = Side::Ours;
    head.feel({ours, enemy(7, {0, 20, 0})});
    REQUIRE(head.known.threats.size() == 1);
    CHECK(head.known.threats[0].source == Vec3{0, 10, 0});
    const Knowledge none;
    CHECK_THROWS_AS(head.part->update({{1, tps}, {1, 1}, {}, {}, {}, none, {}}), std::invalid_argument);
}

TEST_CASE("наблюдательный помнит место точнее") {
    Head sharp_eyed, careless;
    sharp_eyed.character.observation = 1.0f;
    careless.character.observation = 0.0f;
    for (Head* head : {&sharp_eyed, &careless}) {
        head->feel({enemy(7, {0, 40, 0})});
        head->wait(60.0);
    }
    CHECK(sharp_eyed.known.contacts[0].position_error_m < careless.known.contacts[0].position_error_m);
    CHECK(sharp_eyed.known.contacts[0].confidence == careless.known.contacts[0].confidence);
}

TEST_CASE("в толпе помнит ближних, и список не дёргается") {
    Head head;
    std::vector<Percept> crowd;
    for (std::uint32_t i = 0; i < 60; ++i) crowd.push_back(enemy(i, {static_cast<float>(i) - 30.0f, 20.0f + 2.0f * static_cast<float>(i), 0}));
    head.feel(crowd);
    const auto limit = static_cast<std::size_t>(numbers().at("remembered_enemies").value);
    REQUIRE(head.known.contacts.size() == limit);
    CHECK(head.known.threats.size() <= static_cast<std::size_t>(numbers().at("remembered_threats").value));
    for (const Contact& contact : head.known.contacts) CHECK(contact.subject->value < 20);
    const auto next_id = head.known.next_contact_id;
    for (int i = 0; i < 50; ++i) head.feel(crowd);
    CHECK(head.known.next_contact_id == next_id);
    CHECK(head.known.contacts.size() == limit);
}

TEST_CASE("пройденный путь знакомое место, свой окоп остаётся") {
    Head head;
    head.known.familiar.push_back({{-5, 0, 0}, 1.2f});
    for (int i = 0; i <= 100; ++i) {
        head.pose.position = {static_cast<float>(i) * 0.2f, 0, 0};
        head.feel({});
    }
    const auto knows = [&](Vec3 place) {
        for (const FamiliarArea& area : head.known.familiar) {
            if (length(area.center - place) <= area.radius_m) return true;
        }
        return false;
    };
    for (float x = 0.0f; x <= 20.0f; x += 0.5f) CHECK(knows({x, 0, 0}));
    CHECK(knows({-5, 0, 0}));
    CHECK_FALSE(knows({10, 5, 0}));
    const auto count = head.known.familiar.size();
    CHECK(count < 20);
    head.wait(5.0);
    CHECK(head.known.familiar.size() == count);
}

TEST_CASE("новая угроза это строка данных") {
    Catalog extended = catalog();
    ThreatType drone;
    drone.name = "Дрон";
    drone.saved_by = {Protection::Overhead, Protection::Net};
    drone.can_respond = CanRespond::Rarely;
    drone.numbers.set("danger_flare", {0.9, 0, 1, Provenance::Provisional, "проверка"});
    drone.numbers.set("fade_s", {5, 1, 10, Provenance::Provisional, "проверка"});
    extended.threats.push_back(drone);
    const auto part = make_knowledge(extended, numbers());
    const std::vector<Percept> percepts{SeenFlare{{0, 0, 1}, 0.0f}};
    const Knowledge none;
    const auto known = part->update({{1, tps}, {1, 1}, {}, {}, {}, none, percepts, Side::Ours}).knowledge;
    REQUIRE(known.threats.size() == 2);
    CHECK(known.threats[1].type == threat_id("Дрон", extended));
    CHECK(known.threats[1].danger == doctest::Approx(0.9));
    CHECK(known.threats[1].saved_by == drone.saved_by);
    CHECK(known.threats[1].can_respond == CanRespond::Rarely);

    extended.threats.back().numbers.set("danger_smell", {0.9, 0, 1, Provenance::Provisional, "опечатка"});
    CHECK_THROWS_AS(make_knowledge(extended, numbers()), std::invalid_argument);
    CHECK_THROWS_AS(make_knowledge(catalog(), {}), std::out_of_range);
}

TEST_CASE("любое число годится во всём своём диапазоне") {
    const Knowledge none;
    const std::vector<Percept> percepts{enemy(7, {0, 40, 0}), sound(SoundKind::Shot, south, 60.0f), bullet(east, 1.0f)};
    const auto works = [&](const Catalog& with, const ParameterTable& table) {
        const auto part = make_knowledge(with, table);
        Knowledge known = part->update({{1, tps}, {1, 1}, {}, {}, {}, none, percepts, Side::Ours}).knowledge;
        for (Tick tick = 2; tick < 200; ++tick) known = part->update({{tick, tps}, {1, 1}, {}, {}, {}, known, {}, Side::Ours}).knowledge;
        bool good = !known.contacts.empty();
        for (const Contact& c : known.contacts) good = good && is_finite(c.last_position) && c.confidence > 0.0f && c.confidence <= 1.0f && std::isfinite(c.position_error_m);
        for (const Threat& t : known.threats) good = good && is_finite(t.direction) && t.danger >= 0.0f && t.danger <= 1.0f && t.confidence <= 1.0f;
        return good;
    };
    for (const auto& [name, number] : numbers().all()) {
        for (const double edge : {number.min, number.max}) {
            INFO(name, " = ", edge);
            ParameterTable table = numbers();
            Parameter changed = number;
            changed.value = edge;
            table.set(name, changed);
            CHECK(works(catalog(), table));
        }
    }
    for (std::size_t i = 0; i < catalog().threats.size(); ++i) {
        for (const auto& [name, number] : catalog().threats[i].numbers.all()) {
            for (const double edge : {number.min, number.max}) {
                INFO(catalog().threats[i].name, " ", name, " = ", edge);
                Catalog changed = catalog();
                Parameter other = number;
                other.value = edge;
                changed.threats[i].numbers.set(name, other);
                CHECK(works(changed, numbers()));
            }
        }
    }
}

// --- В настоящем бою ---

namespace {

constexpr Tick hides_at = 40;  // дальше врага не видно и не слышно

struct Eyes final : Perception {
    std::vector<Percept> observe(const PerceptionInput& in) const override {
        std::vector<Percept> result;
        if (in.clock.tick > hides_at) return result;
        for (const Body& body : in.world.bodies) {
            if (body.id == in.self.id) continue;
            SeenFighter seen = enemy(body.id.value, body.pose.position, 1.0f);
            seen.side = body.side;
            result.push_back(seen);
        }
        return result;
    }
};
struct Walk final : Actions {
    Vec3 step;
    explicit Walk(Vec3 each) : step(each) {}
    ActionResult advance(const ActionInput& in) const override {
        ActionResult result{in.self.pose, in.self.loadout, in.progress, {}, {}};
        if (in.self.side == Side::Theirs && in.clock.tick > hides_at) result.pose.position = result.pose.position + step;
        return result;
    }
};

struct Ending {
    std::vector<std::uint64_t> memories;  // нашего бойца, по шагам
    Knowledge ours, theirs;
    Vec3 truth;
};

Ending battle(Vec3 enemy_step) {
    BattleSetup setup;
    setup.map = make_flat_map(100.0f, 100.0f);
    for (const auto& [side, y] : {std::pair{Side::Ours, 20.0f}, {Side::Theirs, 60.0f}}) {
        FighterSpec fighter;
        fighter.side = side;
        fighter.pose.position = {50, y, 0};
        setup.fighters.push_back(fighter);
    }
    Parts parts;
    parts.terrain = make_stub_terrain(setup.map);
    parts.navigation = make_stub_navigation();
    parts.perception = std::make_unique<Eyes>();
    parts.knowledge = make_knowledge(catalog(), numbers());
    parts.state = make_stub_state();
    parts.decision = make_stub_decision();
    parts.actions = std::make_unique<Walk>(enemy_step);
    parts.ballistics = make_stub_ballistics();
    parts.journal = make_stub_journal();
    Battle fight(setup, std::move(parts), catalog(), {});
    Ending ending;
    for (int i = 0; i < 60 * tps; ++i) {
        fight.step();
        ending.memories.push_back(fingerprint(fight.minds()[0].knowledge));
    }
    ending.ours = fight.minds()[0].knowledge;
    ending.theirs = fight.minds()[1].knowledge;
    ending.truth = fight.bodies()[1].pose.position;
    return ending;
}

}  // namespace

TEST_CASE("настоящее место врага в память не попадает: скрытый враг ходит по-разному, а память одна и та же") {
    const Ending stays = battle({}), left = battle({-0.03f, 0, 0}), right = battle({0.02f, 0.01f, 0});
    REQUIRE(length(left.truth - stays.truth) > 20.0f);
    REQUIRE(length(right.truth - stays.truth) > 20.0f);
    CHECK(left.memories == stays.memories);
    CHECK(right.memories == stays.memories);
    // Боец ошибается: он думает, что враг там, где его видели.
    REQUIRE(left.ours.contacts.size() == 1);
    CHECK(left.ours.contacts[0].last_position == Vec3{50, 60, 0});
    CHECK(left.ours.contacts[0].confidence < 0.6f);
}

TEST_CASE("в бою каждая сторона считает угрозой другую") {
    const Ending ending = battle({});
    REQUIRE(ending.ours.threats.size() == 1);
    REQUIRE(ending.theirs.threats.size() == 1);
    CHECK(ending.ours.contacts.at(0).side == Side::Theirs);
    CHECK(ending.theirs.contacts.at(0).side == Side::Ours);
    CHECK(degrees_between(ending.ours.threats[0].direction, north) < 1.0f);
    CHECK(degrees_between(ending.theirs.threats[0].direction, south) < 1.0f);
}

// --- Доклады своих ---

namespace {

HeardReport told(Vec3 place, float error, std::optional<Vec3> moved_from = std::nullopt) {
    return {FighterId{3}, ReportKind::Enemy, place, error, 1.0f, moved_from};
}
// Голос слышен из place.
HeardReport about_self(ReportKind kind, Vec3 place) { return {FighterId{3}, kind, place, 2.0f, 1.0f, std::nullopt}; }

}  // namespace

TEST_CASE("о враге узнал со слов: помнит с ошибкой докладчика, не узнаёт в лицо и не думает, что стреляли в него") {
    Head head;
    head.feel({told({0, 60, 0}, 8.0f)});
    REQUIRE(head.known.contacts.size() == 1);
    const Contact& contact = head.known.contacts[0];
    CHECK(contact.side == Side::Theirs);
    CHECK_FALSE(contact.subject);
    CHECK_FALSE(contact.fired_at_me);
    CHECK(contact.last_position == Vec3{0, 60, 0});
    CHECK(contact.position_error_m == 8.0f);
    CHECK(contact.confidence == static_cast<float>(numbers().at("sure_told").value));
    REQUIRE(head.threats(shooter).size() == 1);
    CHECK(head.threats(shooter)[0].source == contact.last_position);

    head.wait(60.0);
    CHECK(head.known.contacts[0].confidence < 0.6f);
    head.feel({enemy(7, {3, 62, 0})});  // увидел сам: это он и есть
    REQUIRE(head.known.contacts.size() == 1);
    CHECK(head.known.contacts[0].subject == FighterId{7});
    CHECK(head.known.contacts[0].position_error_m == 1.0f);

    Head theirs;
    theirs.side = Side::Theirs;
    theirs.feel({told({0, 60, 0}, 8.0f)});
    CHECK(theirs.known.contacts.at(0).side == Side::Ours);
}

TEST_CASE("двое доложили об одном враге: он один. О врагах в разных местах: их двое") {
    Head head;
    head.feel({told({0, 60, 0}, 4.0f), told({4, 62, 0}, 4.0f)});
    CHECK(head.known.contacts.size() == 1);
    head.feel({told({40, 60, 0}, 4.0f)});
    CHECK(head.known.contacts.size() == 2);
}

TEST_CASE("враг перебежал: командир переносит того же, а не заводит второго") {
    Head head;
    head.feel({told({0, 60, 0}, 2.0f)});
    head.wait(6.0);
    head.feel({told({30, 60, 0}, 2.0f, Vec3{0, 60, 0})});
    REQUIRE(head.known.contacts.size() == 1);
    CHECK(head.known.contacts[0].last_position == Vec3{30, 60, 0});
    head.feel({told({-40, 60, 0}, 2.0f)});  // а про этого раньше не говорили
    CHECK(head.known.contacts.size() == 2);
}

TEST_CASE("кого видит сам, того слова не сдвинут") {
    Head head;
    head.feel({enemy(7, {0, 60, 0}), told({3, 60, 0}, 4.0f)});
    REQUIRE(head.known.contacts.size() == 1);
    CHECK(head.known.contacts[0].last_position == Vec3{0, 60, 0});
    head.feel({enemy(7, {0, 60, 0}), told({30, 60, 0}, 2.0f, Vec3{0, 60, 0})});
    CHECK(head.known.contacts.size() == 2);
    CHECK(head.known.contacts[0].last_position == Vec3{0, 60, 0});
}

TEST_CASE("свой доложил, что ранен или без патронов: командир помнит, кто и когда, и что тот жив") {
    Head head;
    SeenFighter mate = enemy(3, {5, 5, 0});
    mate.side = Side::Ours;
    mate.condition = Condition::Incapacitated;
    head.feel({mate});
    head.wait(3.0);
    head.feel({about_self(ReportKind::Wounded, {9, 5, 0})});
    REQUIRE(head.known.contacts.size() == 1);
    CHECK(head.known.contacts[0].said_wounded == head.tick);
    CHECK_FALSE(head.known.contacts[0].said_low_ammo);
    CHECK(head.known.contacts[0].condition == Condition::Active);
    CHECK(head.known.threats.empty());

    Head forgot;  // говорящего он уже не помнил, но узнал по голосу
    forgot.feel({about_self(ReportKind::LowAmmo, {9, 5, 0})});
    REQUIRE(forgot.known.contacts.size() == 1);
    CHECK(forgot.known.contacts[0].subject == FighterId{3});
    CHECK(forgot.known.contacts[0].side == Side::Ours);
    CHECK(forgot.known.contacts[0].said_low_ammo == forgot.tick);
}

TEST_CASE("по голосу место говорящего знает неточно, и хорошую память голос не портит") {
    const float range = static_cast<float>(numbers().at("heard_range_error").value);
    Head head;
    head.feel({about_self(ReportKind::Wounded, {0, 30, 0})});
    REQUIRE(head.known.contacts.size() == 1);
    CHECK(head.known.contacts[0].last_position == Vec3{0, 30, 0});
    CHECK(head.known.contacts[0].position_error_m == doctest::Approx(std::hypot(2.0f, 30.0f * range)));

    SeenFighter mate = enemy(3, {5, 25, 0});
    mate.side = Side::Ours;
    head.feel({mate});
    head.wait(3.0);
    const float remembered = head.known.contacts[0].position_error_m;
    head.feel({about_self(ReportKind::Wounded, {0, 30, 0})});
    CHECK(head.known.contacts[0].last_position == Vec3{5, 25, 0});
    CHECK(head.known.contacts[0].position_error_m <= remembered + 1.0f);
    head.wait(120.0);  // память стала хуже слуха
    REQUIRE(head.known.contacts.size() == 1);
    head.feel({about_self(ReportKind::Wounded, {0, 30, 0})});
    CHECK(head.known.contacts[0].last_position == Vec3{0, 30, 0});
}
