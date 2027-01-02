#include "sample_parts.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <utility>

#include "callsign/navigation/stub.hpp"
#include "callsign/terrain/terrain.hpp"

namespace callsign::sample {
namespace {

// Числа ниже подобраны, чтобы сценка была наглядной. К игре они отношения не имеют.

float flat_distance(Vec3 a, Vec3 b) { return std::hypot(a.x - b.x, a.y - b.y); }
Vec3 direction(Vec3 from, Vec3 to) {
    const Vec3 way = to - from;
    const float far = length(way);
    return far > 0.0f ? way * (1.0f / far) : Vec3{1.0f, 0.0f, 0.0f};
}
bool same_action(const Action& a, const Action& b) {
    return a.kind == b.kind && a.target == b.target && a.stance == b.stance;
}

struct Eyes final : Perception {
    const Terrain& land;
    BodyShapes shapes;
    std::shared_ptr<const Script> script;
    Eyes(const Terrain& land_, const BodyShapes& shapes_, std::shared_ptr<const Script> script_)
        : land(land_), shapes(shapes_), script(std::move(script_)) {}

    std::vector<Percept> observe(const PerceptionInput& in) const override {
        std::vector<Percept> result;
        for (const EventBody& event : in.own_events) {
            if (const auto* miss = std::get_if<NearMiss>(&event)) {
                result.push_back(FeltDanger{miss->weapon, miss->travel_direction * -1.0f, 0.3f, miss->distance_m});
            } else if (const auto* hit = std::get_if<Hit>(&event)) {
                result.push_back(FeltDanger{hit->weapon, hit->travel_direction * -1.0f, 0.5f, 0.0f});
            }
        }
        if ((in.clock.tick + in.self.id.value) % 5 != 0) return result;
        for (const Body& other : in.world.bodies) {
            if (other.side == in.self.side || flat_distance(other.pose.position, in.self.pose.position) > 90.0f) continue;
            const Vec3 chest = other.pose.position + Vec3{0.0f, 0.0f, shapes.at(other.pose).top_m * 0.8f};
            if (!land.visibility({eye_position(shapes, in.self.pose), chest, RayKind::Sight}).visible) continue;
            Side side = other.side;
            for (const ScriptedMistake& m : script->mistakes) {
                if (m.who == in.self.id && m.about == other.id && in.clock.seconds() < static_cast<double>(m.until_s)) side = in.self.side;
            }
            result.push_back(SeenFighter{other.id, side, other.pose.position, 1.0f, other.pose.stance, other.fired});
        }
        return result;
    }
};

struct Memory final : KnowledgePart {
    std::vector<WeaponType> weapons;
    explicit Memory(std::vector<WeaponType> weapons_) : weapons(std::move(weapons_)) {}

    KnowledgeResult update(const KnowledgeInput& in) const override {
        KnowledgeResult result{in.previous, false};
        Knowledge& known = result.knowledge;
        for (Contact& c : known.contacts) {
            c.confidence -= 0.03f * in.clock.dt();
            c.position_error_m += 0.5f * in.clock.dt();
        }
        for (Threat& t : known.threats) t.confidence -= 0.15f * in.clock.dt();
        for (const Percept& percept : in.percepts) {
            if (const auto* seen = std::get_if<SeenFighter>(&percept)) {
                std::erase_if(known.contacts, [&](const Contact& c) { return c.subject == seen->subject; });
                known.contacts.push_back({known.next_contact_id++, seen->subject, seen->side, seen->position,
                                          seen->position_error_m, 1.0f, in.clock.tick});
            } else if (const auto* felt = std::get_if<FeltDanger>(&percept)) {
                const bool bullet = weapons.at(felt->weapon.value).kind == WeaponKind::SmallArm;
                const ThreatTypeId type{bullet ? 0u : 1u};  // порядок в data/common/threats.toml
                std::erase_if(known.threats, [&](const Threat& t) { return t.type == type; });
                Threat threat;
                threat.type = type;
                threat.direction = felt->from_direction;
                threat.direction_error_rad = felt->direction_error_rad;
                threat.confidence = 1.0f;
                threat.danger = felt->distance_m < 2.0f ? 0.9f : 0.5f;
                known.threats.push_back(threat);
            }
        }
        std::erase_if(known.contacts, [](const Contact& c) { return c.confidence <= 0.0f; });
        std::erase_if(known.threats, [](const Threat& t) { return t.confidence <= 0.0f; });
        return result;
    }
};

struct Nerves final : StatePart {
    FighterState update(const StateInput& in) const override {
        FighterState s = in.previous;
        const float shy = 1.0f - 0.8f * in.character.composure;
        const float dt = in.clock.dt();
        s.suppression *= 1.0f - 0.4f * dt;
        s.fear *= 1.0f - 0.02f * dt;
        for (const EventBody& event : in.own_events) {
            if (const auto* hit = std::get_if<Hit>(&event)) {
                s.wounds.push_back(hit->wound);
                s.fear += 0.3f * shy;
                s.suppression += 0.5f;
            } else if (std::holds_alternative<NearMiss>(event)) {
                s.fear += 0.05f * shy;
                s.suppression += 0.15f;
            } else if (const auto* aid = std::get_if<SelfAid>(&event)) {
                if (aid->wound_index < s.wounds.size()) s.wounds[aid->wound_index].bleeding = 0.0f;
            }
        }
        for (const Wound& w : s.wounds) {
            s.blood_loss += w.bleeding * 0.004f * dt;
            if (w.severity >= 0.9f) s.condition = Condition::Dead;
            else if (w.severity >= 0.7f) s.condition = Condition::Incapacitated;
        }
        s.fear = std::min(s.fear, 1.0f);
        s.suppression = std::min(s.suppression, 1.0f);
        s.fear_stage = s.fear > 0.9f ? FearStage::Apathetic : s.fear > 0.5f ? FearStage::SelfFocused : FearStage::Composed;
        return s;
    }
};

struct Prompter final : DecisionPart {
    std::shared_ptr<const Script> script;
    explicit Prompter(std::shared_ptr<const Script> script_) : script(std::move(script_)) {}

    Decision decide(const DecisionInput& in) const override {
        const Cue* now = nullptr;
        for (const Cue& cue : script->cues.at(in.self.id.value)) {
            if (static_cast<double>(cue.at_s) <= in.clock.seconds()) now = &cue;
        }
        if (!now) throw std::logic_error("у бойца учебного боя нет указания на начало боя");
        Decision d;
        d.action = now->action;
        d.keep_current = same_action(in.activity.action, now->action);
        d.score = 0.8f;
        d.reason = now->reason;
        d.rejected = now->rejected;
        return d;
    }
};

struct Leader final : SquadPart {
    std::shared_ptr<const Script> script;
    explicit Leader(std::shared_ptr<const Script> script_) : script(std::move(script_)) {}

    CommandResult command(const CommandInput& in) const override {
        CommandResult result;
        for (const ScriptedOrder& o : script->orders) {
            const double late_s = in.clock.seconds() - static_cast<double>(o.at_s);
            if (o.from == in.self.id && late_s >= 0.0 && late_s < 1.0) {
                result.orders.push_back({o.target, o.order, in.self.pose.position, 50.0f, o.reason});
            }
        }
        return result;
    }
};

struct Hands final : Actions {
    const Terrain& land;
    Catalog catalog;
    std::shared_ptr<const Script> script;
    Hands(const Terrain& land_, const Catalog& catalog_, std::shared_ptr<const Script> script_)
        : land(land_), catalog(catalog_), script(std::move(script_)) {}

    ActionResult advance(const ActionInput& in) const override {
        ActionResult r{in.self.pose, in.self.loadout, in.progress, {}, {}};
        Pose& pose = r.pose;
        ActionProgress& p = r.progress;
        const Action& action = p.action;
        if (in.interrupted) pose.exposed = false;
        p.elapsed_s += in.clock.dt();
        const float t = p.elapsed_s;
        const auto finish = [&] {
            pose.exposed = false;
            p.phase = ActionPhase::Done;
        };
        const auto face = [&](Vec3 point) { pose.facing_rad = std::atan2(point.y - pose.position.y, point.x - pose.position.x); };

        switch (action.kind) {
            case ActionKind::Wait:
                pose.stance = action.stance;
                break;
            case ActionKind::MoveTo: walk(in, r); break;
            case ActionKind::ChangeStance:
                if (t >= 0.5f) {
                    pose.stance = action.stance;
                    finish();
                }
                break;
            case ActionKind::Peek:
                pose.stance = action.stance;
                pose.exposed = true;
                face(action.target);
                if (t >= 4.0f) finish();
                break;
            case ActionKind::Shoot: {
                pose.stance = action.stance;
                pose.exposed = true;
                face(action.target);
                // Пулемёт: очередь из четырёх раз в две секунды. Остальные одиночными.
                const bool machine_gun = catalog.weapons.at(in.self.loadout.weapon.value).name == "ПКМ";
                const Tick beat = (in.clock.tick + 7 * in.self.id.value) % (machine_gun ? 40 : 30);
                if (t < 0.5f || (machine_gun ? beat >= 8 || beat % 2 != 0 : beat != 0)) break;
                if (r.loadout.rounds_loaded == 0) {
                    pose.exposed = false;
                    p.phase = ActionPhase::Failed;
                    break;
                }
                --r.loadout.rounds_loaded;
                r.launches.push_back({{}, in.self.loadout.weapon, muzzle_position(catalog.body, pose), action.target, 0.015f});
                break;
            }
            case ActionKind::Reload:
                if (t <= in.clock.dt() * 1.5f) r.events.push_back(Sound{SoundKind::Reload, pose.position, 10.0f});
                if (t >= 3.5f) {
                    const int taken = std::min(30 - r.loadout.rounds_loaded, r.loadout.rounds_spare);
                    r.loadout.rounds_loaded += taken;
                    r.loadout.rounds_spare -= taken;
                    finish();
                }
                break;
            case ActionKind::ThrowGrenade:
                pose.exposed = true;
                face(action.target);
                if (t >= 1.0f) {
                    --r.loadout.grenades;
                    r.launches.push_back({{}, in.self.loadout.grenade, muzzle_position(catalog.body, pose), action.target, 0.0f});
                    finish();
                }
                break;
            case ActionKind::BandageOther:
            case ActionKind::BandageSelf:
                pose.stance = action.stance;
                if (t >= 15.0f) {
                    --r.loadout.bandages;
                    r.events.push_back(SelfAid{in.self.id, 0, 1.0f});
                    finish();
                }
                break;
        }
        return r;
    }

private:
    void walk(const ActionInput& in, ActionResult& r) const {
        ActionProgress& p = r.progress;
        float speed = 1.5f;
        for (const Cue& cue : script->cues.at(in.self.id.value)) {
            if (!same_action(cue.action, p.action)) continue;
            speed = cue.speed_mps;
            if (p.route.empty()) {
                for (const Vec2 point : cue.route) p.route.push_back({point.x, point.y, land.height_at(point)});
                p.route.push_back(p.action.target);
            }
        }
        r.pose.stance = p.action.stance;
        float left = speed * in.clock.dt();
        Vec3& at = r.pose.position;
        while (left > 0.0f && p.route_step < p.route.size()) {
            const Vec3 next = p.route[p.route_step];
            const float far = flat_distance(at, next);
            if (far > 0.0f) r.pose.facing_rad = std::atan2(next.y - at.y, next.x - at.x);
            if (far <= left) {
                at = next;
                left -= far;
                ++p.route_step;
            } else {
                at.x += (next.x - at.x) * left / far;
                at.y += (next.y - at.y) * left / far;
                left = 0.0f;
            }
        }
        at.z = land.height_at(ground(at));
        if (in.clock.tick % 10 == 0) r.events.push_back(Sound{SoundKind::Footsteps, at, 15.0f});
        if (p.route_step == p.route.size()) p.phase = ActionPhase::Done;
    }
};

struct Flight final : Ballistics {
    const Terrain& land;
    Catalog catalog;
    std::shared_ptr<const Script> script;
    Flight(const Terrain& land_, const Catalog& catalog_, std::shared_ptr<const Script> script_)
        : land(land_), catalog(catalog_), script(std::move(script_)) {}

    BallisticsResult advance(const BallisticsInput& in) const override {
        BallisticsResult r;
        r.projectiles.next_id = in.previous.next_id;
        for (const Projectile& p : in.previous.flying) fly(in, p, r);
        for (const Launch& launch : in.launches) {
            Projectile p;
            p.id = r.projectiles.next_id++;
            p.shooter = launch.shooter;
            p.weapon = launch.weapon;
            p.position = launch.muzzle;
            const WeaponType& weapon = catalog.weapons.at(launch.weapon.value);
            if (weapon.kind == WeaponKind::SmallArm) {
                Random random = in.random.stream(RandomUse::Ballistics, p.id);
                const float miss = launch.aim_error_rad * flat_distance(launch.muzzle, launch.aim_point);
                const Vec3 aim = launch.aim_point + Vec3{random.between(-miss, miss), random.between(-miss, miss), 0.0f};
                p.velocity = direction(launch.muzzle, aim) * static_cast<float>(weapon.numbers.at("muzzle_velocity_mps").value);
                r.events.push_back({p.shooter, ShotFired{p.weapon, launch.muzzle}});
                r.events.push_back({p.shooter, Sound{SoundKind::Shot, launch.muzzle, 300.0f}});
            } else {
                // Мина и граната летят по прямой и рвутся точно там, куда целились.
                p.fuze_s = weapon.kind == WeaponKind::Mortar ? 2.5f : 2.0f;
                p.velocity = (launch.aim_point - launch.muzzle) * (1.0f / *p.fuze_s);
                if (weapon.kind == WeaponKind::Mortar) {
                    r.events.push_back({p.shooter, Sound{SoundKind::Incoming, launch.aim_point, 150.0f}});
                }
            }
            fly(in, p, r);
        }
        for (const ScriptedWound& wound : script->wounds) {
            if (std::llround(wound.at_s * static_cast<float>(in.clock.ticks_per_second)) != in.clock.tick) continue;
            const Vec3 place = in.world.bodies[wound.victim.value].pose.position;
            const Vec3 from = wound.shooter ? in.world.bodies[wound.shooter->value].pose.position : place + Vec3{0.0f, 2.0f, 1.0f};
            r.events.push_back({wound.shooter, Hit{wound.victim, wound.weapon, direction(from, place), wound.wound}});
        }
        return r;
    }

private:
    void fly(const BallisticsInput& in, Projectile p, BallisticsResult& r) const {
        const float dt = in.clock.dt();
        const Vec3 from = p.position;
        p.age_s += dt;
        if (p.fuze_s) {
            p.position = p.position + p.velocity * dt;
            if (p.age_s < *p.fuze_s - dt / 2.0f) {
                r.projectiles.flying.push_back(p);
                return;
            }
            r.events.push_back({p.shooter, Explosion{p.weapon, p.position}});
            r.events.push_back({p.shooter, Sound{SoundKind::Explosion, p.position, 500.0f}});
            for (const Body& body : in.world.bodies) {
                const float far = flat_distance(body.pose.position, p.position);
                if (far > 15.0f || body.condition != Condition::Active) continue;
                r.events.push_back({p.shooter, NearMiss{body.id, p.weapon, body.pose.position, direction(p.position, body.pose.position), far}});
            }
            return;
        }
        Vec3 to = from + p.velocity * dt;
        const VisibilityAnswer way = land.visibility({from, to, RayKind::Bullet});
        if (!way.visible) to = way.blocked_at;
        const Vec3 step = to - from;
        const float squared = dot(step, step);
        for (const Body& body : in.world.bodies) {
            if (p.shooter == body.id || body.condition != Condition::Active || squared <= 0.0f) continue;
            if (p.shooter && in.world.bodies[p.shooter->value].side == body.side) continue;
            const Vec3 chest = body.pose.position + Vec3{0.0f, 0.0f, 1.0f};
            const float share = std::clamp(dot(chest - from, step) / squared, 0.0f, 1.0f);
            const Vec3 near = from + step * share;
            const float far = length(chest - near);
            if (far < 2.5f) r.events.push_back({p.shooter, NearMiss{body.id, p.weapon, near, direction(from, to), far}});
        }
        p.position = to;
        if (way.visible && land.contains(ground(to)) && p.age_s < 1.0f) r.projectiles.flying.push_back(p);
    }
};

}  // namespace

Parts make_sample_parts(const MapDesc& map, const Catalog& catalog, std::shared_ptr<const Script> script) {
    Parts parts;
    parts.terrain = make_terrain(map);
    const Terrain& land = *parts.terrain;
    parts.navigation = make_stub_navigation();
    parts.perception = std::make_unique<Eyes>(land, catalog.body, script);
    parts.knowledge = std::make_unique<Memory>(catalog.weapons);
    parts.state = std::make_unique<Nerves>();
    parts.decision = std::make_unique<Prompter>(script);
    parts.squad = std::make_unique<Leader>(script);
    parts.actions = std::make_unique<Hands>(land, catalog, script);
    parts.ballistics = std::make_unique<Flight>(land, catalog, std::move(script));
    return parts;
}

}  // namespace callsign::sample
