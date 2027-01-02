#pragma once

#include <algorithm>
#include <cstdint>
#include <optional>
#include <vector>

#include "callsign/contracts/ids.hpp"
#include "callsign/contracts/math.hpp"

namespace callsign {

enum class Stance : std::uint8_t { Standing, Crouching, Prone };

// Состояние тела, видимое со стороны.
enum class Condition : std::uint8_t { Active, Incapacitated, Dead };

struct Pose {
    Vec3 position;  // точка на земле под бойцом
    float facing_rad = 0.0f;  // 0 это +X, растёт к +Y
    Stance stance = Stance::Standing;
    bool exposed = false;  // поднялся над укрытием, чтобы смотреть или стрелять
};

struct Loadout {
    WeaponId weapon;
    int rounds_loaded = 0;
    int rounds_spare = 0;
    WeaponId grenade;
    int grenades = 0;
    int bandages = 0;
};

// Тело: правда о мире. Чужому бойцу она доступна только через зрение и слух.
struct Body {
    FighterId id;
    Side side = Side::Ours;
    Pose pose;
    Loadout loadout;
    Condition condition = Condition::Active;
    // Две величины ниже заполняет цикл, для зрения: бегущий заметнее, вспышка выдаёт стрелка.
    Vec3 velocity;       // м/с за последний шаг
    bool fired = false;  // стрелял на последнем шаге
};

// Шесть врождённых черт, 0..1. Значение 0.5 это «средне».
struct Character {
    float composure = 0.5f;    // хладнокровие
    float discipline = 0.5f;   // дисциплина
    float initiative = 0.5f;   // инициатива
    float care = 0.5f;         // забота о своих
    float observation = 0.5f;  // наблюдательность
    float endurance = 0.5f;    // выносливость
};

enum class BodyRegion : std::uint8_t { Head, Torso, Arm, Leg };

struct Wound {
    BodyRegion region = BodyRegion::Torso;
    float severity = 0.0f;  // 0..1
    float bleeding = 0.0f;  // 0..1, ноль значит остановлено
};

// Три ступени страха: собран; думает о себе; апатия.
enum class FearStage : std::uint8_t { Composed, SelfFocused, Apathetic };

// Что пережил. Каждое на время меняет качества, какие и насколько, сказано в data/state/influences.toml.
// Новые добавлять в конец: номера лежат в записях боёв.
enum class MomentKind : std::uint8_t {
    FriendFell,     // упал товарищ
    CommanderFell,  // упал командир
    EnemyFell,      // видел, как упал враг
    BoundWorked,    // перебежка удалась
    WayFailed,      // атака сорвалась или пришлось отходить
    TookPlace,      // взяли место или выбили врага
    EnemyBrokeIn,   // враг в нашем окопе
    Voice,          // голос командира: спокойный бодрит, испуганный тревожит
};

// Одно пережитое. strength это впечатление этого боя, оно затухает. lasting след прошлых боёв, он остаётся.
struct Influence {
    MomentKind kind = MomentKind::FriendFell;
    float strength = 0.0f;  // -1..1
    std::uint16_t times = 0;  // сколько раз в этом бою
    float lasting = 0.0f;     // 0..1
};

// Все величины 0..1, ноль это «ничего нет».
struct FighterState {
    float suppression = 0.0f;  // меняется за секунды
    float fear = 0.0f;         // минуты
    FearStage fear_stage = FearStage::Composed;
    float fatigue = 0.0f;     // часы и сутки
    float hours_awake = 0.0f;  // часы, не 0..1
    float stress = 0.0f;      // дни и недели
    float blood_loss = 0.0f;
    std::vector<Wound> wounds;
    float trust_in_commander = 0.5f;
    float experience = 0.5f;  // обстрелянность: 0 новичок в первом бою, 1 опытный
    Condition condition = Condition::Active;
    float occupied = 0.0f;  // 0..1, какую долю последнего времени был занят делом
    std::vector<Influence> influences = {};
    bool under_fire = false;  // в этом бою по нему уже стреляли
};

// Насколько пережитое действует сейчас: впечатление этого боя вместе со следом прошлых.
inline float weight_of(const Influence& lived) { return std::clamp(lived.strength + lived.lasting, -1.0f, 1.0f); }

enum class OrderKind : std::uint8_t { None, Take, Hold, Cover, Scout, Rescue, Withdraw };

enum class RiskLimit : std::uint8_t { SparePeople, Normal, AtAnyCost };

// Приказ это задача и предел риска. Для решения он лишь один из доводов.
struct Order {
    OrderKind kind = OrderKind::None;
    Vec3 place;
    float radius_m = 0.0f;
    RiskLimit risk = RiskLimit::Normal;
    std::optional<Vec3> watch = {};  // откуда ждать врага, его сектор. У Cover: бить туда, даже если никого не видно. Пусто: не сказано
    bool quietly = false;  // враг этой дороги не видит: идти шагом и смотреть под ноги
};

// Где свой и куда он сейчас пойдёт. Стоит или лежит: from и to одинаковы.
struct OwnWay {
    FighterId who;
    Vec3 from, to;
    float error_m = 0.0f;  // насколько может ошибаться тот, кто это сказал

    // Ближайшее к точке место на его дороге, если смотреть сверху.
    Vec3 nearest(Vec3 point) const {
        const Vec3 way = to - from, off = point - from;
        const float long2 = way.x * way.x + way.y * way.y;
        return long2 > 0.0f ? from + way * std::clamp((off.x * way.x + off.y * way.y) / long2, 0.0f, 1.0f) : from;
    }
    // Место на его дороге, которое ближе всего к линии из a через b.
    Vec3 nearest_to_line(Vec3 a, Vec3 b) const {
        const auto side = [&](Vec3 p) { return (p.x - a.x) * (b.y - a.y) - (p.y - a.y) * (b.x - a.x); };
        const float first = side(from), last = side(to);
        if (first * last < 0.0f) return from + (to - from) * (first / (first - last));
        return std::abs(first) <= std::abs(last) ? from : to;
    }
};

}  // namespace callsign
