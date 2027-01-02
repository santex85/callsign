#pragma once

#include <bit>
#include <cstdint>
#include <optional>
#include <string>
#include <type_traits>
#include <variant>
#include <vector>

#include "callsign/contracts/parts.hpp"

// Отпечаток состояния: одно число, по которому видно, что два боя совпали до последнего бита.
// Поля перечислены через structured bindings: добавил поле в тип, и код не соберётся,
// пока поле не попадёт в отпечаток.

namespace callsign {

class Digest {
public:
    void bits(std::uint64_t value) {
        for (int i = 0; i < 8; ++i) {
            hash_ ^= (value >> (8 * i)) & 0xffu;
            hash_ *= 0x100000001b3ULL;  // FNV-1a
        }
    }

    template <class... Values>
    void all(const Values&... values) {
        (add(*this, values), ...);
    }

    std::uint64_t value() const { return hash_; }

private:
    std::uint64_t hash_ = 0xcbf29ce484222325ULL;
};

template <class T>
    requires(std::is_integral_v<T> || std::is_enum_v<T>)
void add(Digest& d, T v) {
    d.bits(static_cast<std::uint64_t>(v));
}
inline void add(Digest& d, float v) { d.bits(std::bit_cast<std::uint32_t>(v)); }

// Объявлены заранее, чтобы вложенные контейнеры находили друг друга.
template <class T>
void add(Digest& d, const std::optional<T>& v);
template <class T>
void add(Digest& d, const std::vector<T>& v);
template <class... T>
void add(Digest& d, const std::variant<T...>& v);

inline void add(Digest& d, const std::string& v) {
    d.bits(v.size());
    for (const char c : v) d.bits(static_cast<unsigned char>(c));
}
inline void add(Digest& d, FighterId v) { d.bits(v.value); }
inline void add(Digest& d, WeaponId v) { d.bits(v.value); }
inline void add(Digest& d, ThreatTypeId v) { d.bits(v.value); }
inline void add(Digest& d, FlareTypeId v) { d.bits(v.value); }

#define CALLSIGN_DIGEST(Type, ...)                 \
    inline void add(Digest& d, const Type& v) {    \
        const auto& [__VA_ARGS__] = v;             \
        d.all(__VA_ARGS__);                        \
    }

CALLSIGN_DIGEST(Vec2, x, y)
CALLSIGN_DIGEST(Vec3, x, y, z)
CALLSIGN_DIGEST(Pose, position, facing, stance, exposed)
CALLSIGN_DIGEST(Loadout, weapon, loaded, spare, grenade, grenades, bandages)
CALLSIGN_DIGEST(Body, id, side, pose, loadout, condition, velocity, fired)
CALLSIGN_DIGEST(Character, composure, discipline, initiative, care, observation, endurance)
CALLSIGN_DIGEST(Wound, region, severity, bleeding)
CALLSIGN_DIGEST(Influence, kind, strength, times, lasting)
CALLSIGN_DIGEST(FighterState, suppression, fear, stage, fatigue, awake, stress, blood, wounds, trust, experience,
                condition, occupied, influences, under_fire)
CALLSIGN_DIGEST(Order, kind, place, radius, risk, watch, quietly)
CALLSIGN_DIGEST(Threat, type, direction, error, source, confidence, time, danger, saved_by, respond)
CALLSIGN_DIGEST(Contact, id, subject, side, position, error, confidence, noticed, condition, stance, fired_at_me, still_since,
                wounded, low_ammo, gone_since, told_at, shot_at)
CALLSIGN_DIGEST(FamiliarArea, center, radius)
CALLSIGN_DIGEST(Tripwire, from, to, side)
CALLSIGN_DIGEST(Knowledge, contacts, threats, familiar, next_id, tripwires)
CALLSIGN_DIGEST(Action, kind, target, stance, target_stance, rounds, job)
CALLSIGN_DIGEST(ActionProgress, action, phase, elapsed, route, step, blocked, grenade)
CALLSIGN_DIGEST(WeighedArgument, argument, weight)
CALLSIGN_DIGEST(Reason, text, arguments)
CALLSIGN_DIGEST(RejectedOption, action, score, reason)
CALLSIGN_DIGEST(Decision, keep, action, score, reason, rejected)
CALLSIGN_DIGEST(DecisionRecord, fighter, decision)
CALLSIGN_DIGEST(Mind, character, state, knowledge, order, activity, reason, decided_at)
CALLSIGN_DIGEST(Projectile, id, shooter, weapon, position, velocity, age, fuze)
CALLSIGN_DIGEST(Projectiles, flying, next_id)
CALLSIGN_DIGEST(ShotFired, weapon, muzzle)
CALLSIGN_DIGEST(NearMiss, target, weapon, point, direction, distance)
CALLSIGN_DIGEST(Hit, target, weapon, direction, wound)
CALLSIGN_DIGEST(Explosion, weapon, position)
CALLSIGN_DIGEST(Sound, kind, origin, radius)
CALLSIGN_DIGEST(SelfAid, target, wound, stopped)
CALLSIGN_DIGEST(FlareLit, type, position)
CALLSIGN_DIGEST(Why, motive, lived)
CALLSIGN_DIGEST(OrderGiven, target, order, from, radius, reason, why, calm)
CALLSIGN_DIGEST(ReportGiven, target, speaker, kind, place, error, confidence, moved_from, from, radius, about, wire)
CALLSIGN_DIGEST(WireTripped, target, wire)
CALLSIGN_DIGEST(LivedThrough, target, kind, about)
CALLSIGN_DIGEST(PlayerAsked, target, kind, place, risk)
CALLSIGN_DIGEST(StandingAsk, ask, at)
CALLSIGN_DIGEST(AskedOrder, at, order, there, done)
CALLSIGN_DIGEST(ToldOrder, order, at, since)
CALLSIGN_DIGEST(OwnWay, who, from, to, error)
CALLSIGN_DIGEST(Spoken::Matter, noticed, said)
CALLSIGN_DIGEST(Spoken::Enemy, contact, matter, place)
CALLSIGN_DIGEST(Spoken, enemies, wound, wounds, ammo, rounds, in_place, place, fallen, wires)
CALLSIGN_DIGEST(SquadPlan, phase, since, enemy_known, moving, start, aim, aimed, half, lane, told, post, line, attack_since, lost, lost_before, lost_at, leaving, signal, sector, sector_lost, tried,
                helped, patient, helper, help_since, way, stops, leg, moved_at, failed, worked, worked_at, own_at, wanted, keep_clear, wires, idea, idea_since, home, breach, breach_at, pressed_at, breach_count, entry, wires_weighed, mined, asked, why, spoken)
CALLSIGN_DIGEST(Event, cause, body)

#undef CALLSIGN_DIGEST

template <class T>
void add(Digest& d, const std::optional<T>& v) {
    d.bits(v.has_value() ? 1u : 0u);
    if (v) d.all(*v);
}

template <class T>
void add(Digest& d, const std::vector<T>& v) {
    d.bits(v.size());
    for (const T& item : v) d.all(item);
}

template <class... T>
void add(Digest& d, const std::variant<T...>& v) {
    d.bits(v.index());
    std::visit([&d](const auto& item) { d.all(item); }, v);
}

}  // namespace callsign
