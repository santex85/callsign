#include "callsign/ballistics/ballistics.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <stdexcept>
#include <utility>
#include <vector>

#include "arms.hpp"
#include "body_box.hpp"
#include "wounds.hpp"

namespace callsign {
namespace {

constexpr float pi = std::numbers::pi_v<float>;
// Предохранитель на случай, если под миной нет земли. Настоящая падает раньше: при 211 м/с вверх полёт длится 43 секунды.
constexpr float shell_life_s = 120.0f;

Vec3 unit(Vec3 v) { return v * (1.0f / length(v)); }

Vec3 cross(Vec3 a, Vec3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }

// Два независимых отклонения с нормальным распределением (способ Бокса-Мюллера).
std::pair<float, float> deviation(float sigma, Random& random) {
    const float radius = sigma * std::sqrt(-2.0f * std::log(1.0f - random.unit()));
    const float angle = 2.0f * pi * random.unit();
    return {radius * std::cos(angle), radius * std::sin(angle)};
}

// Полёт без сопротивления воздуха.
void fly(Projectile& p, float seconds) {
    p.position = p.position + p.velocity * seconds;
    p.position.z -= 0.5f * gravity_mps2 * seconds * seconds;
    p.velocity.z -= gravity_mps2 * seconds;
    p.age_s += seconds;
}

// Скорость навесного броска в точку. Не хватает силы: бросает под 45 градусов во всю силу, выйдет недолёт.
Vec3 lob(Vec3 from, Vec3 to, float elevation, float max_speed) {
    const Vec3 delta = to - from;
    const float distance = std::hypot(delta.x, delta.y);
    if (distance == 0.0f) return {};
    const auto needed = [&](float angle) {
        const float rise = distance * std::tan(angle) - delta.z;
        if (rise <= 0.0f) return max_speed;
        return distance / std::cos(angle) * std::sqrt(0.5f * gravity_mps2 / rise);
    };
    float speed = needed(elevation);
    if (speed >= max_speed) {
        elevation = pi / 4.0f;
        speed = std::min(needed(elevation), max_speed);
    }
    const float level = speed * std::cos(elevation) / distance;
    return {delta.x * level, delta.y * level, speed * std::sin(elevation)};
}

class Flight final : public Ballistics {
public:
    Flight(const Terrain& terrain, const Catalog& catalog, const ParameterTable& numbers) : terrain_(terrain), shapes_(catalog.body) {
        if (catalog.weapons.empty()) return;
        const auto read = [&](const char* name) { return static_cast<float>(numbers.at(name).value); };
        arms_ = read_arms(catalog, read("casualty_probability"));
        wounds_ = Wounds(numbers);
        burst_height_m_ = read("burst_height_m");
        nearest_burst_m_ = read("nearest_burst_m");
        max_wounds_ = static_cast<int>(read("max_wounds_per_burst"));
        bullet_life_s_ = read("bullet_life_s");
        if (!(nearest_burst_m_ > 0.0f)) throw std::invalid_argument("nearest_burst_m должно быть больше нуля");
        for (const Stance stance : {Stance::Standing, Stance::Crouching, Stance::Prone}) {
            for (const bool exposed : {false, true}) {
                const BodyShape& shape = shapes_.at(stance, exposed);
                body_reach_m_ = std::max(body_reach_m_, std::hypot(shape.half_length_m, shape.half_width_m));
            }
        }
    }

    BallisticsResult advance(const BallisticsInput& input) const override {
        BallisticsResult result;
        result.projectiles.next_id = input.previous.next_id;
        result.projectiles.flying.reserve(input.previous.flying.size() + input.launches.size());
        for (const Projectile& p : input.previous.flying) {
            Random random = input.random.stream(RandomUse::Ballistics, p.id);
            move(p, input, random, result);
        }
        for (const Launch& launch : input.launches) {
            const std::uint64_t id = result.projectiles.next_id++;
            Random random = input.random.stream(RandomUse::Ballistics, id);
            move(start(id, launch, input.clock.dt(), random, result), input, random, result);
        }
        return result;
    }

private:
    // Чем кончился отрезок полёта.
    struct Path {
        Vec3 end;
        bool stopped = false;
        const Body* target = nullptr;
        Vec3 wound_point;  // в осях тела
    };

    const Arm& arm(WeaponId id) const { return arms_.at(id.value); }

    Projectile start(std::uint64_t id, const Launch& launch, float dt, Random& random, BallisticsResult& result) const {
        const Arm& weapon = arm(launch.weapon);
        if (!is_finite(launch.muzzle) || !is_finite(launch.aim_point) || !(launch.aim_error_rad >= 0.0f)) {
            throw std::invalid_argument("у выстрела неверные числа");
        }
        Projectile p{id, launch.shooter, launch.weapon, launch.muzzle, {}, 0.0f, std::nullopt};
        const auto [side, along] = deviation(std::hypot(launch.aim_error_rad, weapon.spread_rad), random);
        const Vec3 delta = launch.aim_point - launch.muzzle;
        const float distance = length(delta);

        if (weapon.kind == WeaponKind::SmallArm) {
            if (distance == 0.0f) throw std::invalid_argument("стрелок целится в собственный ствол");
            // Ствол приподнят ровно настолько, чтобы пуля упала в точку прицеливания.
            const Vec3 aim = unit(delta * (weapon.max_speed_mps / distance) +
                                  Vec3{0.0f, 0.0f, 0.5f * gravity_mps2 * distance / weapon.max_speed_mps});
            const Vec3 right = std::abs(aim.z) < 0.99f ? unit(cross(aim, {0.0f, 0.0f, 1.0f})) : Vec3{1.0f, 0.0f, 0.0f};
            p.velocity = unit(aim + right * side + cross(right, aim) * along) * weapon.max_speed_mps;
            result.events.push_back({launch.shooter, ShotFired{launch.weapon, launch.muzzle}});
            result.events.push_back({launch.shooter, Sound{SoundKind::Shot, launch.muzzle, weapon.shot_audible_m}});
            return p;
        }

        // У навесного полёта разброс это сдвиг точки падения.
        const Vec3 landing = launch.aim_point + Vec3{side * distance, along * distance, 0.0f};
        p.velocity = lob(launch.muzzle, landing, weapon.elevation_rad, weapon.max_speed_mps);
        p.fuze_s = weapon.kind == WeaponKind::Grenade ? random.between(weapon.fuze_min_s, weapon.fuze_max_s) : impact_age(p, dt);
        return p;
    }

    // Когда мина упадёт, если ей никто не помешает. Шаги те же, что в полёте, поэтому и ответ тот же.
    float impact_age(Projectile p, float dt) const {
        while (p.age_s < shell_life_s) {
            const Vec3 from = p.position;
            const float age = p.age_s;
            fly(p, dt);
            const Vec3 end = p.position;
            const Path path = ground_path(from, end);
            if (path.stopped) return age + dt * length(path.end - from) / length(end - from);
        }
        return shell_life_s;  // падать не на что
    }

    Path ground_path(Vec3 from, Vec3 to) const {
        const VisibilityAnswer answer = terrain_.visibility({from, to, RayKind::Bullet});
        if (!answer.visible) return {answer.blocked_at, true, nullptr, {}};
        // За краем карты земли нет. Чтобы мина и там упала, продолжаем крайнюю высоту.
        if (to.z < from.z && !terrain_.contains(ground(to))) {
            const float height = terrain_.height_at(ground(to));
            if (to.z <= height) {
                const float t = std::clamp((from.z - height) / (from.z - to.z), 0.0f, 1.0f);
                return {from + (to - from) * t, true, nullptr, {}};
            }
        }
        return {to, false, nullptr, {}};
    }

    // Первое, что встретилось: земля, препятствие или живой человек. Себя стрелок не задевает.
    Path path_through(Vec3 from, Vec3 to, std::optional<FighterId> shooter, const WorldView& world) const {
        Path path = ground_path(from, to);
        const Vec3 open = path.end;
        float first = 2.0f;
        near_segment(from, open, body_reach_m_, world, [&](const Body& body) {
            if (body.id == shooter) return;
            const BodyBox box = box_of(body);
            const auto crossing = box.crossing(from, open);
            if (!crossing || crossing->first >= first) return;
            first = crossing->first;
            path = {from + (open - from) * first, true, &body, box.struck(from, open, *crossing)};
        });
        return path;
    }

    BodyBox box_of(const Body& body) const { return {body.pose, shapes_.at(body.pose)}; }

    // Живые, кто может оказаться ближе radius к отрезку. Мёртвому ни рана, ни страх уже не нужны.
    template <class Visit>
    void near_segment(Vec3 a, Vec3 b, float radius, const WorldView& world, Visit&& visit) const {
        const Vec3 half = (b - a) * 0.5f;
        world.nearby.for_each_near(ground(a + half), std::hypot(half.x, half.y) + radius, [&](FighterId id) {
            const Body& body = world.bodies[id.value];
            if (body.condition != Condition::Dead) visit(body);
        });
    }

    void move(Projectile p, const BallisticsInput& input, Random& random, BallisticsResult& result) const {
        const Arm& weapon = arm(p.weapon);
        const float dt = input.clock.dt();
        bool flies_on = false;
        if (weapon.kind == WeaponKind::SmallArm) flies_on = move_bullet(p, weapon, dt, input.world, random, result);
        else if (weapon.kind == WeaponKind::Grenade) flies_on = move_grenade(p, weapon, dt, input.world, random, result);
        else flies_on = move_shell(p, weapon, dt, input.world, random, result);
        if (flies_on) result.projectiles.flying.push_back(p);
    }

    bool move_bullet(Projectile& p, const Arm& weapon, float dt, const WorldView& world, Random& random,
                     BallisticsResult& result) const {
        const Projectile before = p;
        fly(p, dt);
        const Path path = path_through(before.position, p.position, p.shooter, world);
        const Vec3 direction = unit(p.position - before.position);

        std::vector<Vec3> cracks;
        near_segment(before.position, path.end, std::max(weapon.near_miss_m, weapon.crack_audible_m) + body_reach_m_, world,
                     [&](const Body& body) {
                         if (body.id == p.shooter || &body == path.target) return;
                         const BodyBox box = box_of(body);
                         // Пролёт относится к тому шагу, на котором пуля миновала бойца. Иначе один пролёт
                         // попал бы в два соседних шага. Пуля, которая здесь остановилась, дальше не полетит.
                         const bool approached = dot(box.center() - before.position, before.velocity) > 0.0f;
                         const bool still_approaching = dot(box.center() - p.position, p.velocity) > 0.0f;
                         if (!approached || (still_approaching && !path.stopped)) return;
                         const Vec3 closest = box.closest_on(before.position, path.end);
                         const float distance = box.distance(closest);
                         if (distance <= weapon.near_miss_m) {
                             result.events.push_back({p.shooter, NearMiss{body.id, p.weapon, closest, direction, distance}});
                         }
                         // Щелчок пули слышен вдоль всего её пути. Новый звук только для того, кому не слышны уже созданные.
                         const Vec2 ear = ground(body.pose.position);
                         const auto heard = [&](Vec3 crack) { return std::hypot(crack.x - ear.x, crack.y - ear.y) <= weapon.crack_audible_m; };
                         if (heard(closest) && std::none_of(cracks.begin(), cracks.end(), heard)) cracks.push_back(closest);
                     });
        for (const Vec3 crack : cracks) {
            result.events.push_back({p.shooter, Sound{SoundKind::BulletCrack, crack, weapon.crack_audible_m}});
        }
        if (path.target) {
            const Wound wound = wounds_.make(box_of(*path.target), path.target->pose.stance, path.wound_point, random);
            result.events.push_back({p.shooter, Hit{path.target->id, p.weapon, direction, wound}});
        }
        const bool left_map = terrain_.contains(ground(before.position)) && !terrain_.contains(ground(p.position));
        return !path.stopped && !left_map && p.age_s < bullet_life_s_;
    }

    bool move_grenade(Projectile& p, const Arm& weapon, float dt, const WorldView& world, Random& random,
                      BallisticsResult& result) const {
        const float left = p.fuze_s.value() - p.age_s;
        const Vec3 from = p.position;
        fly(p, std::min(dt, left));
        const Path path = ground_path(from, p.position);
        p.position = path.end;
        if (path.stopped) p.velocity = {};  // упала и лежит; от стены падает вниз
        if (left > dt) return true;
        explode(p, weapon, world, random, result);
        return false;
    }

    bool move_shell(Projectile& p, const Arm& weapon, float dt, const WorldView& world, Random& random,
                    BallisticsResult& result) const {
        const Projectile before = p;
        fly(p, dt);
        const Path path = path_through(before.position, p.position, p.shooter, world);
        // Звук подлёта один раз. Если весь полёт короче, он начинается сразу.
        const float warning_at = std::max(p.fuze_s.value() - weapon.incoming_s, 0.0f);
        if (before.age_s <= warning_at && warning_at < p.age_s) {
            result.events.push_back({p.shooter, Sound{SoundKind::Incoming, before.position, weapon.incoming_audible_m}});
        }
        if (!path.stopped) return p.age_s < shell_life_s;
        p.position = path.end;
        explode(p, weapon, world, random, result);
        return false;
    }

    void explode(const Projectile& p, const Arm& weapon, const WorldView& world, Random& random, BallisticsResult& result) const {
        result.events.push_back({p.shooter, Explosion{p.weapon, p.position}});
        result.events.push_back({p.shooter, Sound{SoundKind::Explosion, p.position, weapon.explosion_audible_m}});
        // Осколки летят не из самой земли, а от середины корпуса. Под низким потолком выше него не поднимаемся.
        Vec3 burst = p.position + Vec3{0.0f, 0.0f, burst_height_m_};
        const VisibilityAnswer above = terrain_.visibility({p.position, burst, RayKind::Bullet});
        if (!above.visible) burst = above.blocked_at;

        near_segment(burst, burst, std::max(weapon.fragment_range_m, weapon.near_miss_m) + body_reach_m_, world, [&](const Body& body) {
            const BodyBox box = box_of(body);
            const float distance = box.distance(burst);
            if (distance <= weapon.fragment_range_m && hit_by_fragments(p, weapon, burst, body, box, random, result)) return;
            if (distance > weapon.near_miss_m) return;
            const Vec3 away = box.center() - burst;
            const Vec3 direction = length(away) > 0.0f ? unit(away) : Vec3{0.0f, 0.0f, 1.0f};
            result.events.push_back({p.shooter, NearMiss{body.id, p.weapon, burst, direction, distance}});
        });
    }

    // Сколько осколков летит в силуэт, столько и бросаем, каждый в свою случайную точку тела.
    // Долетел ли он, решает земля: бруствер закрывает ровно то, что за ним.
    bool hit_by_fragments(const Projectile& p, const Arm& weapon, Vec3 burst, const Body& body, const BodyBox& box, Random& random,
                          BallisticsResult& result) const {
        const BodyShape& shape = box.shape();
        const Vec3 away = box.turn_in(box.center() - burst);
        const float level = std::hypot(away.x, away.y);
        const float distance = std::max(length(away), nearest_burst_m_);
        const Vec3 forward = level > 0.0f ? Vec3{away.x / level, away.y / level, 0.0f} : Vec3{1.0f, 0.0f, 0.0f};
        const float half_span = shape.half_width_m * std::abs(forward.x) + shape.half_length_m * std::abs(forward.y);
        const float side_area = 2.0f * half_span * shape.top_m * std::min(level / distance, 1.0f);
        const float top_area = 4.0f * shape.half_width_m * shape.half_length_m * std::clamp(-away.z / distance, 0.0f, 1.0f);
        const float expected = weapon.fragments * (side_area + top_area) / (4.0f * pi * distance * distance);

        int wounds = 0;
        // Число осколков по закону Пуассона: складываем промежутки между ними.
        for (float sum = -std::log(1.0f - random.unit()); sum < expected && wounds < max_wounds_; sum -= std::log(1.0f - random.unit())) {
            Vec3 point;
            if (random.unit() * (side_area + top_area) < side_area) {
                const float side = random.between(-half_span, half_span);
                point = {-forward.y * side, forward.x * side, random.between(0.0f, shape.top_m)};
            } else {
                point = {random.between(-shape.half_length_m, shape.half_length_m),
                         random.between(-shape.half_width_m, shape.half_width_m), shape.top_m};
            }
            const Vec3 target = box.to_world(point);
            if (!terrain_.visibility({burst, target, RayKind::Bullet}).visible) continue;
            const Vec3 path = target - burst;
            const Vec3 beyond = target + path;
            if (const auto crossing = box.crossing(burst, beyond)) point = box.struck(burst, beyond, *crossing);
            const Vec3 direction = length(path) > 0.0f ? unit(path) : Vec3{0.0f, 0.0f, 1.0f};
            result.events.push_back({p.shooter, Hit{body.id, p.weapon, direction, wounds_.make(box, body.pose.stance, point, random)}});
            ++wounds;
        }
        return wounds > 0;
    }

    const Terrain& terrain_;
    BodyShapes shapes_;
    std::vector<Arm> arms_;
    Wounds wounds_;
    float body_reach_m_ = 0.0f;  // дальше этого от точки под бойцом тело не выступает
    float burst_height_m_ = 0.0f;
    float nearest_burst_m_ = 0.0f;
    float bullet_life_s_ = 0.0f;
    int max_wounds_ = 0;
};

}  // namespace

std::unique_ptr<Ballistics> make_ballistics(const Terrain& terrain, const Catalog& catalog, const ParameterTable& numbers) {
    return std::make_unique<Flight>(terrain, catalog, numbers);
}

}  // namespace callsign
