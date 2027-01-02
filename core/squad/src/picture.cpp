#include "picture.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

#include "reports.hpp"

namespace callsign {

namespace {
constexpr float never = std::numeric_limits<float>::max();
}

float distance_to_way(Vec3 place, Vec3 from, Vec3 to) {
    const Vec3 way = to - from, off = place - from;
    const float square = way.x * way.x + way.y * way.y;
    const float share = square > 0.0f ? std::clamp((off.x * way.x + off.y * way.y) / square, 0.0f, 1.0f) : 0.0f;
    return flat_distance(place, from + way * share);
}

Picture::Picture(const SquadNumbers& numbers, const Terrain& terrain, const CommandInput& input) : n_(numbers), terrain_(terrain), in_(input) {
    for (const FighterId id : in_.squad.members) men.push_back(man(id));
    for (const Vec3 place : in_.squad.enemy_places) dangers.push_back({place, 0.0f, never, false});
    for (const Contact& c : in_.knowledge.contacts) {
        if (is_known_foe(c) && terrain_.contains(ground(c.last_position))) add(c);
    }
}

Picture::Man Picture::man(FighterId id) const {
    if (id == in_.self.id) {
        const Loadout& own = in_.self.loadout;
        return {in_.self.pose.position, std::nullopt, in_.since_shot_s.value_or(never), own.rounds_spare <= 0};
    }
    const Contact* known = contact_of(in_.knowledge, id);
    if (!known) return {std::nullopt, std::nullopt, never, false};
    if (known->condition == Condition::Incapacitated) return {std::nullopt, known->last_position, never, false};
    if (known->condition == Condition::Dead) return {std::nullopt, std::nullopt, never, false};
    return {known->last_position, std::nullopt, known->shot_at ? past_s(*known->shot_at) : never, known->said_low_ammo.has_value(), known->position_error_m};
}

// Враг в показанном окопе это тот же окоп, двое рядом это одно место.
void Picture::add(const Contact& c) {
    const float shot_s = c.shot_at ? past_s(*c.shot_at) : never;
    const float seen_s = std::min(c.subject && !c.still_since ? past_s(c.last_noticed) : never, c.told_at ? past_s(*c.told_at) : never);
    const float hurt_s = c.fired_at_me ? past_s(*c.fired_at_me) : never;
    const float alive_s = std::min({shot_s, seen_s, hurt_s});
    for (Danger& d : dangers) {
        if (flat_distance(d.place, c.last_position) > n_.aim_keep_m) continue;
        if (c.position_error_m < n_.cover_radius_m && alive_s < d.alive_s) d.place = c.last_position;
        d.alive_s = std::min(d.alive_s, alive_s);
        d.known = true;
        return;
    }
    dangers.push_back({c.last_position, c.position_error_m, alive_s, true});
}

// Кто шумит, но неизвестно чей, врагом не считается, пока не стреляет в самого командира издали от своих.
// Своих, чьи выстрелы он слышит сбоку, командир часто помнит второй раз, как неизвестных.
bool Picture::is_foe(const Contact& c) const {
    // Сейчас в лицо не видит, а там своя группа огня или полоса, по которой идут свои: враг почудился.
    if (!c.subject || past_s(c.last_noticed) > n_.fail_s) {
        const auto& attack = in_.squad.attack_from;
        const Vec3 goal = in_.squad.task.place;
        if (in_.squad.helpers_at && flat_distance(c.last_position, *in_.squad.helpers_at) < n_.own_near_m + c.position_error_m) return false;
        if (attack && flat_distance(c.last_position, goal) > n_.lift_m && distance_to_way(c.last_position, *attack, goal) < n_.own_near_m + c.position_error_m) return false;
    }
    if (c.side) return *c.side != in_.self.side;
    return c.fired_at_me && std::ranges::none_of(in_.knowledge.contacts, [&](const Contact& own) {
        return own.side == in_.self.side && flat_distance(own.last_position, c.last_position) < n_.own_near_m + own.position_error_m;
    }) && flat_distance(in_.self.pose.position, c.last_position) >= n_.own_near_m;
}

float Picture::unseen_s(const Contact& c) const { return past_s(std::max(c.last_noticed, c.told_at.value_or(-1))); }

bool Picture::is_known_foe(const Contact& c) const {
    return is_foe(c) && c.confidence >= n_.enemy_confidence && (!c.condition || *c.condition == Condition::Active);
}

bool Picture::bullets_near() const {
    return std::ranges::any_of(in_.knowledge.contacts, [&](const Contact& c) { return c.fired_at_me && past_s(*c.fired_at_me) < n_.quiet_s && is_foe(c); });
}

}  // namespace callsign
