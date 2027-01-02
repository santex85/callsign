#pragma once

#include <cstdint>
#include <optional>
#include <variant>

#include "callsign/contracts/fighter.hpp"
#include "callsign/contracts/ids.hpp"
#include "callsign/contracts/map.hpp"
#include "callsign/contracts/math.hpp"

namespace callsign {

// Выстрел из стрелкового оружия, со вспышкой. По нему цикл ставит Body::fired.
struct ShotFired {
    WeaponId weapon;
    Vec3 muzzle;
};

// Пуля, осколок или взрыв прошли рядом с бойцом.
struct NearMiss {
    FighterId target;
    WeaponId weapon;
    Vec3 closest_point;
    Vec3 travel_direction;  // единичный вектор, куда летело
    float distance_m = 0.0f;
};

struct Hit {
    FighterId target;
    WeaponId weapon;
    Vec3 travel_direction;
    Wound wound;
};

struct Explosion {
    WeaponId weapon;
    Vec3 position;
};

enum class SoundKind : std::uint8_t { Shot, BulletCrack, Incoming, Explosion, Footsteps, Reload, Voice };

// Звук слышат те, кто ближе audible_radius_m. Точное место знает только часть «зрение и слух».
struct Sound {
    SoundKind kind = SoundKind::Shot;
    Vec3 origin;
    float audible_radius_m = 0.0f;
};

// Боец закончил перевязку себя. Рану меняет часть «состояние».
inline constexpr std::uint32_t worst_wound = 0xffffffffu;  // перевязал другой: берёт рану, из которой течёт сильнее всего

struct SelfAid {
    FighterId target;
    std::uint32_t wound_index = 0;
    float bleeding_stopped = 0.0f;  // 0..1, сколько кровотечения убрано
};

// Осветительная мина раскрылась и загорелась. Что горит сейчас, лежит в WorldView::flares.
struct FlareLit {
    FlareTypeId type;
    Vec3 position;
};

// Задел растяжку ногой и почувствовал это. Взорвётся, когда догорит запал.
struct WireTripped {
    FighterId target;
    Tripwire wire;
};

// Почему командир так приказал. Новые добавлять в конец: номера лежат в записях боёв.
enum class OrderReason : std::uint8_t {
    None,
    NoEnemyKnown,  // врага не знает, ведёт всех к цели
    PinEnemy,      // знает врага, сначала прижать его огнём
    EnemyQuiet,    // враг притих, можно сделать рывок
    CoverBound,    // другая половина бежит
    Approach,      // подойти скрытно, пока враг не видит
    WatchThere,    // враг оттуда, держать место и смотреть туда
    Leave,         // не вышло или потери велики: отход
    Sector,        // держать свой сектор
    MainThreat,    // общий огонь по главной угрозе
    Replace,       // встать на место выбывшего
    NewPlace,      // отсюда не достать, сменить место
    SaveAmmo,      // патронов мало, только смотреть
    Aid,           // помочь раненому
    Settle,        // бой стих: закрепиться и наблюдать
    GoStraight,    // замысел: идти прямо
    FlankLeft,     // замысел: обойти слева, как на карте
    FlankRight,    // и справа
    HoldForFlank,  // держать огнём тех, кто мешает идущим
    BreakIn,       // врываться в окоп
    ChangeWay,     // этот подход не вышел, назад и другим
    MinedWay,      // на подходе растяжки: назад и другим
    JoinTrench,    // свои уже в окопе, идти к ним безопаснее, чем лежать здесь
    MeetThem,      // к окопу кто-то подходит: собраться там и ждать его
    SealTrench,    // враг в окопе: перекрыть его с этой стороны
    GatherOwn,     // отрезан или один: к своим
    ThrowOut,      // их мало, наших рядом хватает: выбить
    Player,        // так велел игрок
};

// Чем замысел командира не такой, какой был бы у среднего человека на его месте. Новые добавлять в конец.
enum class Motive : std::uint8_t { None, Bold, Cautious, Novice, Veteran, Afraid, Lived };
struct Why {
    Motive motive = Motive::None;
    MomentKind lived = MomentKind::FriendFell;  // только у Lived: что именно пережил
};

// Приказ голосом одному бойцу. Услышит ли он, решает цикл: дальше audible_radius_m от говорящего слов не разобрать.
struct OrderGiven {
    FighterId target;
    Order order;
    Vec3 from;  // где стоял говорящий
    float audible_radius_m = 0.0f;
    OrderReason reason = OrderReason::None;
    Why why = {};
    float calm = 0.0f;  // -1..1: каким голосом сказано, от испуганного до спокойного
};

// Чего игрок хочет от одного бойца. Сам боец этого не слышит: приказ передаёт командир отделения, теми же словами и тем же путём, что и свои.
struct PlayerAsked {
    FighterId target;
    OrderKind kind = OrderKind::None;  // None: пусть им снова распоряжается командир
    Vec3 place;
    RiskLimit risk = RiskLimit::Normal;
};

// О чём докладывают. Новые добавлять в конец: номера лежат в записях боёв.
enum class ReportKind : std::uint8_t {
    Enemy,    // «враг там»
    Wounded,  // «я ранен»
    LowAmmo,  // «мало патронов»
    InPlace,  // «я на месте»
    Fallen,   // «он упал»
    Noise,    // «там кто-то есть»: слышит, но не видит и не знает кто
    Wire,     // «здесь растяжка»
};

// Доклад голосом одному бойцу, командиру. Это мнение говорящего, в нём те же ошибки, что у него в голове.
// Доходит по тем же правилам, что и приказ.
struct ReportGiven {
    FighterId target;
    FighterId speaker;  // своего узнают по голосу
    ReportKind kind = ReportKind::Enemy;
    Vec3 place;  // где враг. В докладе о себе о месте не говорят, здесь пусто
    float place_error_m = 0.0f;
    float confidence = 0.0f;
    std::optional<Vec3> moved_from;  // где говорящий называл этого же врага раньше
    Vec3 from;                       // где стоял говорящий
    float audible_radius_m = 0.0f;
    std::optional<FighterId> about = {};  // кто упал
    std::optional<Tripwire> wire = {};
};

// Боец что-то пережил: об этом он узнал сам или услышал.
struct LivedThrough {
    FighterId target;
    MomentKind kind = MomentKind::FriendFell;
    std::optional<FighterId> about = {};
};

using EventBody = std::variant<ShotFired, NearMiss, Hit, Explosion, Sound, SelfAid, FlareLit, OrderGiven, ReportGiven, WireTripped, LivedThrough, PlayerAsked>;

// Событие с настоящим виновником. Виновника видит журнал, бойцам цикл отдаёт только body.
struct Event {
    std::optional<FighterId> cause;
    EventBody body;
};

// Кого событие касается лично. Пусто: никого конкретного.
inline std::optional<FighterId> event_target(const EventBody& body) {
    if (const auto* miss = std::get_if<NearMiss>(&body)) return miss->target;
    if (const auto* hit = std::get_if<Hit>(&body)) return hit->target;
    if (const auto* aid = std::get_if<SelfAid>(&body)) return aid->target;
    if (const auto* given = std::get_if<OrderGiven>(&body)) return given->target;
    if (const auto* report = std::get_if<ReportGiven>(&body)) return report->target;
    if (const auto* tripped = std::get_if<WireTripped>(&body)) return tripped->target;
    if (const auto* moment = std::get_if<LivedThrough>(&body)) return moment->target;
    return std::nullopt;
}

// Свои шаги, выстрелы и голос боец не принимает за чужие: цикл ему их не отдаёт.
// Взрыв своей гранаты слышит и он.
inline bool heard_by_its_cause(SoundKind kind) { return kind == SoundKind::Explosion || kind == SoundKind::Incoming; }

// Резкая опасность: боец думает сразу, не дожидаясь своей очереди.
inline bool is_sharp_danger(const EventBody& body) {
    return std::holds_alternative<NearMiss>(body) || std::holds_alternative<Hit>(body);
}

}  // namespace callsign
