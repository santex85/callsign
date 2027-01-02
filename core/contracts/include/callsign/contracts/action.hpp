#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "callsign/contracts/fighter.hpp"
#include "callsign/contracts/math.hpp"

namespace callsign {

enum class ActionKind : std::uint8_t {
    Wait,
    MoveTo,
    ChangeStance,
    Peek,
    Shoot,
    Reload,
    ThrowGrenade,
    BandageSelf,
    BandageOther,  // target: где лежит раненый, до него не дальше вытянутой руки
};

// Чем боец занят. Дело держится, пока не случится важное, а шаги внутри него меняются.
enum class Job : std::uint8_t { None, Shelter, Watch, Search, Fight, Suppress, Reload, Grenade, Bandage, TakeCover, Obey, Retreat, Aid };

struct Action {
    ActionKind kind = ActionKind::Wait;
    Vec3 target;  // куда бежать, смотреть, стрелять. Это мнение бойца, а не правда
    Stance stance = Stance::Crouching;
    std::optional<Stance> target_stance;  // в какой позе боец видел того, в кого стреляет. Пусто: не знает
    std::uint32_t rounds = 0;  // сколько пуль выпустить по этому месту. Ноль: сколько выйдет
    Job job = Job::None;  // ради какого дела
};

enum class ActionPhase : std::uint8_t { Running, Done, Failed, Interrupted };

// Где граната при броске: ещё не достал, в руке без чеки, улетела.
enum class GrenadeIn : std::uint8_t { Pouch, Hand, Air };

// Ход выполнения. Всё, что нужно запомнить между шагами, лежит здесь, а не внутри части.
struct ActionProgress {
    Action action;
    ActionPhase phase = ActionPhase::Done;
    float elapsed_s = 0.0f;
    std::vector<Vec3> route;
    std::uint32_t route_step = 0;
    float blocked_s = 0.0f;  // сколько времени пройти мешают другие люди
    GrenadeIn grenade = GrenadeIn::Pouch;  // только у броска
};

// Доводы, из которых складывается решение.
enum class Argument : std::uint8_t { Threat, State, Character, Order, RiskLimit, Trust, Knowledge, Supplies, Cover };

struct WeighedArgument {
    Argument argument = Argument::Threat;
    float weight = 0.0f;  // плюс за поступок, минус против
};

// Причина: короткая фраза для игрока и доводы для разбора.
struct Reason {
    std::string text;
    std::vector<WeighedArgument> arguments;
};

struct RejectedOption {
    Action action;
    float score = 0.0f;
    Reason reason;
};

struct Decision {
    bool keep_current = false;  // продолжать начатое, поле action тогда не читается
    Action action;
    float score = 0.0f;
    Reason reason;
    std::vector<RejectedOption> rejected;
};

}  // namespace callsign
