#pragma once

#include <cstdint>
#include <optional>
#include <variant>
#include <vector>

#include "callsign/contracts/clock.hpp"
#include "callsign/contracts/event.hpp"
#include "callsign/contracts/fighter.hpp"
#include "callsign/contracts/threat.hpp"

namespace callsign {

// Ощущения: единственный путь, которым сведения о мире попадают в голову бойца.

struct SeenFighter {
    // Только чтобы узнать того же человека снова. Пусто: видел лишь вспышку и не знает, кто стрелял.
    std::optional<FighterId> subject;
    std::optional<Side> side;  // пусто: не понял, свой или чужой
    Vec3 position;             // как показалось
    float position_error_m = 0.0f;
    std::optional<Stance> stance;  // пусто: позу не разглядел
    bool firing = false;
    std::optional<Condition> condition;  // пусто: не понял, в строю он, ранен или убит
    std::optional<float> looks_own = {};  // side пусто, но что-то разглядел: 0 похож на чужого, 1 на своего. Бывает ошибкой
};

struct HeardSound {
    SoundKind kind = SoundKind::Shot;
    Vec3 direction;
    float direction_error_rad = 0.0f;
    std::optional<float> distance_m;
};

// Почувствовал на себе: пролетело рядом или попало.
struct FeltDanger {
    WeaponId weapon;
    Vec3 from_direction;
    float direction_error_rad = 0.0f;
    float distance_m = 0.0f;  // ноль: попало
};

// Увидел горящую осветительную мину.
struct SeenFlare {
    Vec3 direction;
    float age_s = 0.0f;  // ноль: вспыхнула только что
};

using Percept = std::variant<SeenFighter, HeardSound, FeltDanger, SeenFlare>;

// Что боец помнит о другом человеке.
struct Contact {
    std::uint32_t id = 0;              // номер внутри памяти этого бойца
    std::optional<FighterId> subject;  // пусто: только слышал
    std::optional<Side> side;
    Vec3 last_position;
    float position_error_m = 0.0f;
    float confidence = 0.0f;  // 0..1, падает со временем
    Tick last_noticed = 0;
    std::optional<Condition> condition;  // пусто: не понял, в строю он, ранен или убит
    std::optional<Stance> stance;        // каким видел в последний раз. Пусто: только слышал
    std::optional<Tick> fired_at_me = {};  // когда в последний раз пуля с его стороны прошла вплотную или попала
    std::optional<Tick> still_since = {};  // с какого шага лежит, не шевелится и не стреляет. Пусто: подаёт признаки жизни или состояние понятно
    std::optional<float> looks_own = {};   // пока side пусто: на кого похож, 0 на чужого, 1 на своего. Пусто: не разглядел ничего
};

// Место, которое боец знает, даже если сейчас его не видит: свой окоп, пройденный путь.
struct FamiliarArea {
    Vec3 center;
    float radius_m = 0.0f;
};

// Что сказали перед боем. Общими словами: сторона света и места групп, а не люди.
struct Briefing {
    Vec3 foe_from;                 // откуда ждать врага: направление длиной 1
    std::vector<Vec3> own_places;  // где стоят другие группы своих и куда их послали
};

// Картина боя в голове бойца. Может быть неверной.
struct Knowledge {
    std::vector<Contact> contacts;
    std::vector<Threat> threats;
    std::vector<FamiliarArea> familiar;
    std::uint32_t next_contact_id = 0;
    std::optional<Briefing> briefing = {};  // пусто: ничего не сказали
};

}  // namespace callsign
