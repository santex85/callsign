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

// Смотрел туда, где помнит человека, и никого не заметил.
struct LookedEmpty {
    std::uint32_t contact = 0;  // Contact::id
    float missed = 0.0f;        // 0..1: с какой вероятностью заметил бы его, будь он там
};

// Свой доложил голосом. Поля те же, что в ReportGiven, но в докладе о себе place это откуда послышался голос,
// а place_error_m насколько неточно направление. Ошибку расстояния на слух добавляет память.
struct HeardReport {
    FighterId speaker;
    ReportKind kind = ReportKind::Enemy;
    Vec3 place;
    float place_error_m = 0.0f;
    float confidence = 0.0f;
    std::optional<Vec3> moved_from;
    std::optional<FighterId> about = {};  // кто упал
    std::optional<Tripwire> wire = {};
};

// Заметил растяжку или задел её.
struct FoundWire {
    Tripwire wire;
};

using Percept = std::variant<SeenFighter, HeardSound, FeltDanger, SeenFlare, HeardReport, LookedEmpty, FoundWire>;

// Что боец помнит о другом человеке.
struct Contact {
    std::uint32_t id = 0;              // номер внутри памяти этого бойца
    std::optional<FighterId> subject;  // пусто: только слышал
    std::optional<Side> side;
    Vec3 last_position;
    float position_error_m = 0.0f;
    float confidence = 0.0f;  // 0..1: есть ли он вообще где-то рядом. Падает со временем
    Tick last_noticed = 0;
    std::optional<Condition> condition;  // пусто: не понял, в строю он, ранен или убит
    std::optional<Stance> stance;        // каким видел в последний раз. Пусто: только слышал
    std::optional<Tick> fired_at_me = {};  // когда в последний раз пуля с его стороны прошла вплотную или попала
    std::optional<Tick> still_since = {};  // с какого шага лежит, не шевелится и не стреляет. Пусто: подаёт признаки жизни или состояние понятно
    std::optional<Tick> gone_since = {};  // с какого шага знает, что на прежнем месте его нет. Пусто: думает, что он там
    std::optional<Tick> said_wounded = {};   // когда этот свой в последний раз доложил, что ранен
    std::optional<Tick> said_low_ammo = {};  // и что у него мало патронов
    std::optional<Tick> told_at = {};  // когда свой в последний раз доложил, что видит его сейчас
    std::optional<Tick> shot_at = {};  // когда в последний раз видел или слышал, как он стреляет
    float there = 1.0f;  // 0..1: на прежнем ли он месте. Падает, когда смотрит туда и никого не видит
};

// Место, которое боец знает, даже если сейчас его не видит: свой окоп, пройденный путь.
struct FamiliarArea {
    Vec3 center;
    float radius_m = 0.0f;
};

// Картина боя в голове бойца. Может быть неверной.
struct Knowledge {
    std::vector<Contact> contacts;
    std::vector<Threat> threats;
    std::vector<FamiliarArea> familiar;
    std::uint32_t next_contact_id = 0;
    std::vector<Tripwire> tripwires = {};  // о каких растяжках знает
};

}  // namespace callsign
