#pragma once

#include <memory>
#include <vector>

#include "callsign/contracts/parts.hpp"

namespace callsign::sample {

// Одна строка расписания: с какой секунды боец что делает и почему.
struct Cue {
    float at_s = 0.0f;
    Action action;
    Reason reason;
    std::vector<RejectedOption> rejected;
    std::vector<Vec2> route;  // точки перед целью, только для MoveTo
    float speed_mps = 1.5f;
};

struct ScriptedWound {
    float at_s = 0.0f;
    FighterId victim;
    std::optional<FighterId> shooter;
    WeaponId weapon;
    Wound wound;  // сила от 0.7 валит с ног, от 0.9 убивает
};

// Боец принимает врага за своего, пока не поймёт.
struct ScriptedMistake {
    float until_s = 0.0f;
    FighterId who;
    FighterId about;
};

// Командир говорит приказ. Он думает раз в секунду, поэтому скажет не позже чем через секунду после at_s.
struct ScriptedOrder {
    float at_s = 0.0f;
    FighterId from;
    FighterId target;
    Order order;
    OrderReason reason = OrderReason::None;
};

struct Script {
    std::vector<std::vector<Cue>> cues;  // по бойцам, время растёт
    std::vector<ScriptedWound> wounds;
    std::vector<ScriptedMistake> mistakes;
    std::vector<ScriptedOrder> orders;
};

// Части, которые играют по расписанию. Журнал подставляет тот, кто зовёт.
Parts make_sample_parts(const MapDesc& map, const Catalog& catalog, std::shared_ptr<const Script> script);

}  // namespace callsign::sample
