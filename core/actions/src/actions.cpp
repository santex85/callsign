#include "callsign/actions/actions.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <optional>

#include "callsign/contracts/formulas.hpp"
#include "crowd.hpp"
#include "numbers.hpp"

namespace callsign {
namespace {

constexpr float probe_m = 0.125f;       // на столько вперёд смотрим под ноги: половина клетки земли
constexpr float graze_m = 0.03f;        // так мелко ищем на пути углы стенок: срезанный угол это уже подъём
constexpr float around_m = 10.0f;       // на столько вперёд смотрим, есть ли на пути стенки
constexpr float waist_m = 0.5f;         // на этой высоте боец упирается в препятствие; задана вместе с поиском пути
constexpr float body_heights_m[] = {0.05f, 0.25f, waist_m};  // на этих высотах ищем, не мешает ли что шагнуть вбок
constexpr float renew_m = 10.0f;        // столько осталось до промежуточной точки: пора искать путь дальше
constexpr float aligned_rad = 0.02f;    // повернулся
constexpr float run_cone_rad = pi / 3;  // бежать начинает, не довернувшись до конца

// Этап действия. Лежит в ActionProgress::route_step: своего места между шагами у части нет.
struct Stage {
    enum Name : std::uint32_t { Prepare, Main, After };
    std::uint32_t name = Prepare;
    std::uint32_t count = 0;  // сделано выстрелов; у выглядывания исходная поза; у перевязки сделанные шаги
    std::uint32_t since = 0;  // шаг от начала действия, на котором этап начался

    static constexpr std::uint32_t max_count = 0xFFF, max_since = 0xFFFF;
    static Stage unpack(std::uint32_t bits) { return {bits >> 28u, (bits >> 16u) & max_count, bits & max_since}; }
    std::uint32_t pack() const { return (name << 28u) | (std::min(count, max_count) << 16u) | std::min(since, max_since); }
};

float angle_between(float from, float to) { return std::remainder(to - from, 2.0f * pi); }

// Черта или опыт: в factor раз больше на нижнем краю шкалы и во столько же меньше на верхнем, у среднего 1.
float by_trait(float factor, float trait) { return std::pow(factor, 1.0f - 2.0f * unit(trait)); }

bool same_pose(const Pose& a, const Pose& b) { return a.stance == b.stance && a.exposed == b.exposed; }

Pose with(Pose pose, Stance stance, bool exposed) {
    pose.stance = stance;
    pose.exposed = exposed;
    return pose;
}

class Doer final : public Actions {
public:
    Doer(const Terrain& terrain, const Navigation& navigation, const Catalog& catalog, const ParameterTable& numbers)
        : terrain_(terrain), navigation_(navigation), shapes_(catalog.body) {
        if (catalog.weapons.empty()) return;
        n_ = read_numbers(numbers);
        weapons_ = read_weapons(catalog);
    }

    ActionResult advance(const ActionInput& in) const override {
        ActionResult out{in.self.pose, in.self.loadout, in.progress, {}, {}};
        if (in.progress.phase != ActionPhase::Running) return out;
        if (in.interrupted && continues(*in.interrupted, in.progress.action)) {
            const Action wanted = in.progress.action;
            out.progress = *in.interrupted;
            out.progress.phase = ActionPhase::Running;
            out.progress.action = wanted;
        }
        out.progress.elapsed_s += in.clock.dt();
        if (weapons_.empty()) {
            if (out.progress.action.kind != ActionKind::Wait) out.progress.phase = ActionPhase::Failed;
            return out;
        }

        const Crowd crowd(shapes_, in);
        if (out.progress.action.kind == ActionKind::MoveTo) {
            move(in, out, crowd);
            return out;
        }
        settle(out.pose, in.clock.dt());
        make_room(in, out, crowd);
        Stage stage = Stage::unpack(out.progress.route_step);
        switch (out.progress.action.kind) {
            case ActionKind::Wait: assume(with(out.pose, out.pose.stance, false), in, out, stage); break;
            case ActionKind::ChangeStance:
                if (assume(with(out.pose, out.progress.action.stance, false), in, out, stage)) finish(out);
                break;
            case ActionKind::Peek: peek(in, out, stage, crowd); break;
            case ActionKind::Shoot: shoot(in, out, stage, crowd); break;
            case ActionKind::Reload: reload(in, out, stage); break;
            case ActionKind::ThrowGrenade: throw_grenade(in, out, stage, crowd); break;
            case ActionKind::BandageSelf: bandage(in, out, stage); break;
            case ActionKind::BandageOther: bandage_other(in, out, stage); break;
            case ActionKind::MoveTo: break;
        }
        out.progress.route_step = stage.pack();
        return out;
    }

    PathNeed path_need(const ActionInput& in) const override {
        const Action& action = in.progress.action;
        if (weapons_.empty() || in.progress.phase != ActionPhase::Running || action.kind != ActionKind::MoveTo) return PathNeed::None;
        const bool resumed = in.interrupted && continues(*in.interrupted, action);
        const ActionProgress& walked = resumed ? *in.interrupted : in.progress;
        return path_need(in.self.pose.position, walked.route, walked.route_step, action.target);
    }

private:
    static void finish(ActionResult& out) { out.progress.phase = ActionPhase::Done; }
    static void fail(ActionResult& out) { out.progress.phase = ActionPhase::Failed; }

    static std::uint32_t ticks(const ActionInput& in, const ActionResult& out) {
        return static_cast<std::uint32_t>(std::lround(out.progress.elapsed_s * static_cast<float>(in.clock.ticks_per_second)));
    }
    static float in_stage(const ActionInput& in, const ActionResult& out, const Stage& stage) {
        return static_cast<float>(ticks(in, out) - std::min(stage.since, ticks(in, out))) * in.clock.dt();
    }
    // Сравнение с запасом на округление: иначе 0,3 с становятся то шестью шагами, то семью.
    static bool reached(float time, float needed) { return time >= needed - 1e-3f; }
    static void next_stage(const ActionInput& in, const ActionResult& out, Stage& stage, Stage::Name name) {
        stage.name = name;
        stage.since = ticks(in, out);
    }

    // Прервали тем же самым: боец не бросает начатое. Ожидание и смена позы продолжают сами себя.
    bool continues(const ActionProgress& old, const Action& wanted) const {
        if (old.action.kind != wanted.kind) return false;
        const Vec3 shift = old.action.target - wanted.target;
        const bool same_place = std::hypot(shift.x, shift.y) <= n_.resume_m;
        switch (wanted.kind) {
            case ActionKind::MoveTo: return same_place && old.action.stance == wanted.stance;
            case ActionKind::ChangeStance: return old.action.stance == wanted.stance;
            case ActionKind::Peek:
            case ActionKind::Shoot:
            case ActionKind::ThrowGrenade: return same_place;
            default: return true;
        }
    }

    // --- Состояние бойца ---

    // Сколько мешают раны: одни в полную силу, остальные частично, перевязанные слабее.
    float wound_burden(const FighterState& state, BodyRegion matters) const {
        float sum = 0.0f;
        for (const Wound& wound : state.wounds) {
            sum += wound.severity * (wound.region == matters ? 1.0f : n_.other_wound_share) *
                   (wound.bleeding > 0.0f ? 1.0f : n_.treated_wound_share);
        }
        return std::min(sum, 1.0f);
    }
    static float stress(const FighterState& state) { return unit(std::max(state.suppression, state.fear)); }

    // Во сколько раз медленнее работают руки.
    float slowdown(const ActionInput& in) const {
        return (1.0f + n_.stress_slowdown * stress(in.state)) * (1.0f + n_.arm_wound_slowdown * wound_burden(in.state, BodyRegion::Arm)) *
               by_trait(n_.novice_slowdown, in.state.experience);
    }

    float aim_error(const ActionInput& in, const ActionWeapon& weapon) const {
        const FighterState& s = in.state;
        return weapon.aim_error_rad * std::pow(n_.under_fire_error, unit(s.suppression)) *
               std::pow(n_.fear_error, unit(s.fear)) * std::pow(n_.fatigue_error, unit(s.fatigue)) *
               by_trait(n_.novice_error, s.experience) * (1.0f + n_.arm_wound_error * wound_burden(s, BodyRegion::Arm));
    }

    float speed(const ActionInput& in, Stance stance) const {
        const float fresh = stance == Stance::Standing ? n_.run_mps : stance == Stance::Crouching ? n_.crouch_mps : n_.crawl_mps;
        return fresh * (1.0f - n_.fatigue_speed_loss * unit(in.state.fatigue)) *
               (1.0f - n_.leg_wound_speed_loss * wound_burden(in.state, BodyRegion::Leg));
    }

    // --- Поза ---

    float pose_time(const Pose& from, const Pose& to) const {
        float time = 0.0f;
        const auto level = [](Stance s) { return 2 - static_cast<int>(s); };
        for (int at = level(from.stance); at < level(to.stance); ++at) time += at == 0 ? n_.crouch_from_prone_s : n_.stand_from_crouch_s;
        for (int at = level(from.stance); at > level(to.stance); --at) time += at == 2 ? n_.crouch_from_stand_s : n_.prone_from_crouch_s;
        // Высунуться или спрятаться отдельно нужно, только если стойка та же: иначе это часть одного движения.
        if (time == 0.0f && from.exposed != to.exposed) time = to.exposed ? n_.expose_s : n_.hide_s;
        return time;
    }

    // Принимает позу. Она меняется в конце движения, сразу целиком. true: поза уже нужная.
    bool assume(const Pose& wanted, const ActionInput& in, ActionResult& out, const Stage& stage) const {
        if (same_pose(out.pose, wanted)) return true;
        if (!reached(in_stage(in, out, stage), pose_time(out.pose, wanted))) return false;
        out.pose.stance = wanted.stance;
        out.pose.exposed = wanted.exposed;
        return true;
    }

    // Поворачивается к направлению. true: повернулся.
    // Лежащему длинное тело мешает развернуться: ждёт, пока сосед подвинется, но не дольше patience_s.
    bool turn(ActionResult& out, float to_rad, float dt, const Crowd& crowd) const {
        Pose turned = out.pose;
        const bool aligned = turn(turned, to_rad, dt);
        float& blocked = out.progress.blocked_s;
        if (out.pose.stance == Stance::Prone && turned.facing_rad != out.pose.facing_rad && !crowd.fits(turned) && !reached(blocked, n_.patience_s)) {
            blocked += dt;
            return false;
        }
        out.pose = turned;
        return aligned;
    }
    bool turn(Pose& pose, float to_rad, float dt) const {
        const float left = angle_between(pose.facing_rad, to_rad);
        const float most = n_.turn_radps * dt;
        if (std::abs(left) <= most) {
            pose.facing_rad = std::remainder(to_rad, 2.0f * pi);
            return true;
        }
        pose.facing_rad = std::remainder(pose.facing_rad + std::copysign(most, left), 2.0f * pi);
        return std::abs(left) - most <= aligned_rad;
    }
    bool face(ActionResult& out, Vec3 target, float dt, const Crowd& crowd) const {
        const float dx = target.x - out.pose.position.x, dy = target.y - out.pose.position.y;
        return std::hypot(dx, dy) < 0.01f || turn(out, std::atan2(dy, dx), dt, crowd);
    }

    float ground_at(Vec3 point) const { return terrain_.contains(ground(point)) ? terrain_.height_at(ground(point)) : point.z; }

    // Сорвался с незаконченного подъёма или стоял не на земле.
    void settle(Pose& pose, float dt) const { pose.position.z = std::max(ground_at(pose.position), pose.position.z - n_.drop_mps * dt); }

    // Позы, из которых боец пробует достать: сначала нынешняя, затем всё выше и выше.
    std::array<std::optional<Pose>, 7> higher_poses(const Pose& now) const {
        std::array<std::optional<Pose>, 7> poses;
        std::size_t count = 0;
        poses[count++] = now;
        for (int s = static_cast<int>(now.stance); s >= 0; --s) {
            for (const bool exposed : {false, true}) poses[count++] = with(now, static_cast<Stance>(s), exposed);
        }
        return poses;
    }

    Vec3 on_ground(Vec3 target) const { return {target.x, target.y, ground_at(target)}; }

    // В середину силуэта, который видел. Не знает, какой он: так низко, чтобы попасть и в лежащего.
    float aim_height(const Action& action) const {
        return action.target_stance ? 0.5f * shapes_.at(*action.target_stance, false).top_m : n_.unknown_aim_m;
    }

    // Точка на высоте height над target, до которой проходит луч. Закрыта: чуть выше края того, что её закрывает.
    std::optional<Vec3> reachable(Vec3 from, Vec3 target, float wanted_m, RayKind ray) const {
        const float top = shapes_.at(Stance::Standing, true).top_m;
        const auto clear = [&](float height) {
            return terrain_.visibility({from, on_ground(target) + Vec3{0.0f, 0.0f, height}, ray}).visible;
        };
        const auto at = [&](float height) { return on_ground(target) + Vec3{0.0f, 0.0f, height}; };
        if (clear(wanted_m)) return at(wanted_m);
        for (float height = wanted_m + 0.1f; height < top; height += 0.1f) {
            if (!clear(height)) continue;
            const float better = std::min(height + n_.aim_margin_m, top);
            return at(clear(better) ? better : height);
        }
        return std::nullopt;
    }

    // --- Передвижение ---

    // Последняя точка пути это сама цель, а не промежуточная. Запас нужен, когда цель подвинули на ходу.
    bool leads_to(const std::vector<Vec3>& route, Vec3 target) const {
        return std::hypot(route.back().x - target.x, route.back().y - target.y) <= n_.resume_m;
    }

    PathNeed path_need(Vec3 at, const std::vector<Vec3>& route, std::uint32_t step, Vec3 target) const {
        if (route.empty()) return PathNeed::Now;
        if (leads_to(route, target)) return PathNeed::None;
        if (step >= route.size()) return PathNeed::Now;
        float left = 0.0f;
        for (std::size_t i = step; i < route.size() && left <= renew_m; ++i) {
            left += std::hypot(route[i].x - at.x, route[i].y - at.y);
            at = route[i];
        }
        return left <= renew_m ? PathNeed::Soon : PathNeed::None;
    }

    // --- Другие люди рядом ---

    // Стоит или лежит на ком-то: отползает или отшагивает, не влезая на стенку и не упираясь в стену.
    // Если боец сейчас ложится, место освобождает заранее, под то тело, которое будет.
    void make_room(const ActionInput& in, ActionResult& out, const Crowd& crowd) const {
        if (crowd.empty()) return;
        const Action& action = out.progress.action;
        Pose wanted = out.pose;
        if (action.kind == ActionKind::ChangeStance) wanted.stance = action.stance;
        if (action.kind == ActionKind::BandageSelf) wanted.stance = bandage_stance(out);
        if (out.progress.blocked_s > 0.0f) {  // не мог повернуться
            wanted.facing_rad = std::atan2(action.target.y - wanted.position.y, action.target.x - wanted.position.x);
        }
        const Vec2 push = crowd.push(wanted);
        const float needed = std::hypot(push.x, push.y);
        if (needed < 1e-3f) {
            if (crowd.overlap(out.pose, true) <= 0.0f) out.progress.blocked_s = 0.0f;
            return;
        }
        const float most = std::min(needed, speed(in, out.pose.stance == Stance::Prone ? Stance::Prone : Stance::Crouching) * in.clock.dt());
        for (const float turned : {0.0f, -pi / 4, pi / 4, -pi / 2, pi / 2}) {
            const Vec2 way = rotated({push.x / needed, push.y / needed}, turned);
            const float free = crowd.room(out.pose, way, most);
            if (free < 0.1f * most || !can_sidestep(out.pose.position, way, free)) continue;
            out.pose.position.x += way.x * free;
            out.pose.position.y += way.y * free;
            out.pose.position.z = ground_at(out.pose.position);
            return;
        }
    }

    static Vec2 rotated(Vec2 v, float angle) {
        const float c = std::cos(angle), s = std::sin(angle);
        return {v.x * c - v.y * s, v.x * s + v.y * c};
    }

    // В сторону шагают только по ровному и туда, где тело не упрётся в стену.
    bool can_sidestep(Vec3 at, Vec2 way, float metres) const {
        const Vec3 to{at.x + way.x * metres, at.y + way.y * metres, at.z};
        if (!terrain_.contains(ground(to)) || std::abs(ground_at(to) - at.z) > n_.step_m) return false;
        const float body = shapes_.at(Stance::Standing, false).half_width_m;
        for (const float side : {0.0f, -pi / 4, pi / 4}) {  // идёт наискось к стене: упрётся плечом
            const Vec2 edge = rotated(way, side);
            const Vec3 shoulder{to.x + edge.x * body, to.y + edge.y * body, to.z};
            if (!free_way(at, shoulder)) return false;
        }
        return true;
    }

    // Нет ли между точками стены или чего-то низкого: бревна, наката. Путь такое обходит, значит и здесь не переступает.
    bool free_way(Vec3 from, Vec3 to) const {
        return std::none_of(std::begin(body_heights_m), std::end(body_heights_m), [&](float height) {
            const Vec3 up{0.0f, 0.0f, height};
            return terrain_.visibility({from + up, to + up, RayKind::Bullet}).blocker == Blocker::Obstacle;
        });
    }

    // Сколько метров стенок выше шага между двумя точками.
    float climb_to(Vec3 from, Vec3 to) const {
        const float dx = to.x - from.x, dy = to.y - from.y, distance = std::hypot(dx, dy);
        float sum = 0.0f, last = ground_at(from);
        for (float at = graze_m; at <= std::min(distance, around_m); at += graze_m) {
            const float next = ground_at({from.x + dx / distance * at, from.y + dy / distance * at, from.z});
            if (next - last > n_.step_m) sum += next - last;
            last = next;
        }
        return sum;
    }

    struct Stride {
        Vec2 way;
        float metres = 0.0f;
    };
    // Как пройти мимо людей, если прямо мешают.
    Stride pass_by(const Pose& pose, Vec2 way, float wanted_m, Vec3 goal, const Crowd& crowd) const {
        Stride best{way, crowd.room(pose, way, wanted_m)};
        float score = best.metres;
        if (best.metres >= 0.9f * wanted_m) return best;
        const float handy = crowd.side(way);
        for (int step = 1; step <= 7; ++step) {
            for (const float side : {-1.0f, 1.0f}) {
                const float angle = side * static_cast<float>(step) * pi / 12.0f;
                const Vec2 turned = rotated(way, angle);
                const float free = crowd.room(pose, turned, wanted_m);
                const float gain = free * (std::cos(angle) + 0.3f) - (side != handy ? 0.3f * wanted_m : 0.0f);
                if (gain <= score || !can_sidestep(pose.position, turned, free)) continue;
                const Vec3 there = pose.position + Vec3{turned.x * free, turned.y * free, 0.0f};
                // Отсюда до точки пути всё ещё должно быть пусто.
                if (!free_way(there, goal)) continue;
                best = {turned, free};
                score = gain;
            }
        }
        return best;
    }

    // Куда шагнуть вбок, чтобы дальше идти без подъёма. Пусто: стенка на пути настоящая.
    std::optional<Vec2> off_the_corner(const Pose& pose, Vec2 way, float metres, Vec3 goal, float rise) const {
        const float climb = std::max(climb_to(pose.position, goal), rise);  // краешек угла мог и проскочить
        for (const float aside : {0.125f, 0.25f, 0.5f}) {
            for (const float side : {-1.0f, 1.0f}) {
                const Vec2 turned = rotated(way, side * pi / 2);
                if (!can_sidestep(pose.position, turned, aside) || !can_sidestep(pose.position, turned, metres)) continue;
                const Vec3 there = pose.position + Vec3{turned.x * aside, turned.y * aside, 0.0f};
                if (climb_to(there, goal) < climb - n_.step_m) return turned;
            }
        }
        return std::nullopt;
    }

    void move(const ActionInput& in, ActionResult& out, const Crowd& crowd) const {
        ActionProgress& p = out.progress;
        const float dt = in.clock.dt();
        const PathNeed need = path_need(out.pose.position, p.route, p.route_step, p.action.target);
        // Со стенки путь не ищут: сначала долезть или спрыгнуть.
        const bool on_feet = out.pose.position.z <= ground_at(out.pose.position);
        if (in.may_find_path && (need == PathNeed::Now || (need == PathNeed::Soon && on_feet))) {
            auto route = navigation_.find_path_start({on_ground(out.pose.position), on_ground(p.action.target)});
            if (!route) return fail(out);
            if (route->empty()) return finish(out);
            p.route = std::move(*route);
            p.route_step = 0;
        } else if (need == PathNeed::Now) {  // пока ждёт, встаёт и поворачивается в ту сторону
            if (assume(with(out.pose, p.action.stance, false), in, out, Stage{})) face(out, p.action.target, dt, crowd);
            return settle(out.pose, dt);
        }
        // Поза меняется в начале и до конца пути остаётся той же, поэтому отсчёт от начала действия.
        if (!assume(with(out.pose, p.action.stance, false), in, out, Stage{})) return settle(out.pose, dt);

        const Vec3 start = out.pose.position;
        // Долго не пускают: протискивается боком, медленнее. Иначе в узком окопе встречные стояли бы вечно.
        const bool squeezing = !crowd.empty() && reached(p.blocked_s, n_.patience_s);
        const float mps = speed(in, p.action.stance) * (squeezing ? n_.squeeze_share : 1.0f);
        const float before_m = left_to(p, start);
        bool hindered = false;
        float left = dt;
        while (left > 1e-5f && p.route_step < p.route.size()) {
            Vec3& at = out.pose.position;
            const Vec3 goal = p.route[p.route_step];
            const float dx = goal.x - at.x, dy = goal.y - at.y;
            const float distance = std::hypot(dx, dy);
            if (distance < 1e-3f) {
                ++p.route_step;
                continue;
            }
            if (left == dt) {
                const float heading = std::atan2(dy, dx);
                turn(out.pose, heading, dt);
                if (std::abs(angle_between(out.pose.facing_rad, heading)) > run_cone_rad) return settle(out.pose, dt);
            }
            const float look = std::min(probe_m, distance);
            const Vec2 ahead{at.x + dx / distance * look, at.y + dy / distance * look};
            if (!terrain_.contains(ahead)) return fail(out);
            const float here = ground_at(at), next = terrain_.height_at(ahead);
            if (next - here > n_.climb_max_m) return fail(out);
            const float stride = std::min(look, mps * left);
            const float landing = ground_at({at.x + dx / distance * stride, at.y + dy / distance * stride, at.z});
            const float rise_ahead = std::max(next, landing) - here;
            if (rise_ahead > n_.step_m && at.z <= here && !crowd.empty()) {
                // Сбился с пути, обходя человека, и срезал угол окопа: отходит от стенки, а не лезет на неё.
                if (const auto way = off_the_corner(out.pose, {dx / distance, dy / distance}, mps * left, goal, rise_ahead)) {
                    at.x += way->x * mps * left;
                    at.y += way->y * mps * left;
                    at.z = ground_at(at);
                    left = 0.0f;
                    continue;
                }
            }
            if (next - here > n_.step_m && at.z < next) {  // стенка: сначала подняться
                const float rise = std::min(next - at.z, n_.climb_mps * left);
                at.z = rise == next - at.z ? next : at.z + rise;
                left -= rise / n_.climb_mps;
                continue;
            }
            if (next - here <= n_.step_m && at.z > here) {  // спрыгнул: сначала приземлиться
                const float fall = std::min(at.z - here, n_.drop_mps * left);
                at.z = fall == at.z - here ? here : at.z - fall;
                left -= fall / n_.drop_mps;
                continue;
            }
            if (!crowd.empty() && !squeezing) {
                const Stride way = pass_by(out.pose, {dx / distance, dy / distance}, stride, goal, crowd);
                if (way.metres < stride || way.way.x != dx / distance || way.way.y != dy / distance) {
                    hindered = true;
                    at.x += way.way.x * way.metres;
                    at.y += way.way.y * way.metres;
                    const float under = ground_at(at);
                    if (at.z < under || at.z - under <= n_.step_m) at.z = under;
                    left -= stride / mps;
                    continue;
                }
            }
            at.x = stride == distance ? goal.x : at.x + dx / distance * stride;
            at.y = stride == distance ? goal.y : at.y + dy / distance * stride;
            // Ступенька не замедляет, с обрыва боец падает на следующем витке.
            const float under = ground_at(at);
            if (at.z < under || at.z - under <= n_.step_m) at.z = under;
            left -= stride / mps;
        }
        const Vec3 waist{0.0f, 0.0f, waist_m};
        if (terrain_.visibility({start + waist, out.pose.position + waist, RayKind::Bullet}).blocker == Blocker::Obstacle) {
            out.pose.position = start;
            return fail(out);
        }
        slide_apart(out.pose, start, 0.5f * mps * dt, crowd, p);
        footsteps(in, start, out);
        if (squeezing) {
            if (crowd.overlap(out.pose, true) <= 0.0f) p.blocked_s = 0.0f;
        } else if (hindered && before_m - left_to(p, out.pose.position) < 0.3f * mps * dt) {
            p.blocked_s += dt;
            // Место занято, но боец уже рядом: остаётся здесь, а не лезет на того, кто пришёл раньше.
            if (reached(p.blocked_s, n_.patience_s) && near_taken_target(p, out.pose, crowd)) return finish(out);
        } else {
            p.blocked_s = 0.0f;
        }
        if (p.route_step < p.route.size()) return;
        if (out.pose.position.z > ground_at(out.pose.position)) settle(out.pose, dt);
        else if (leads_to(p.route, p.action.target)) finish(out);
    }

    // Идёт или ползёт, задевая соседа: на ходу отходит вбок. Иначе двое в одну сторону так и ползли бы друг на друге.
    void slide_apart(Pose& pose, Vec3 start, float most, const Crowd& crowd, const ActionProgress& p) const {
        const float dx = pose.position.x - start.x, dy = pose.position.y - start.y, walked = std::hypot(dx, dy);
        if (crowd.empty() || walked < 1e-4f || p.route_step >= p.route.size() || crowd.overlap(pose, true) <= 0.0f) return;
        const Vec2 left{-dy / walked, dx / walked};
        const Vec2 push = crowd.push(pose);
        const float aside = push.x * left.x + push.y * left.y;
        const float metres = std::min(std::abs(aside), most);
        const Vec2 way{std::copysign(left.x, left.x * aside), std::copysign(left.y, left.y * aside)};
        const Vec3 there = pose.position + Vec3{way.x * metres, way.y * metres, 0.0f};
        if (metres < 1e-3f || !can_sidestep(pose.position, way, metres) || !free_way(there, p.route[p.route_step])) return;
        pose.position = {there.x, there.y, ground_at(there)};
    }

    // Сколько до ближайшей точки пути, а если она пройдена, то ноль.
    static float left_to(const ActionProgress& p, Vec3 at) {
        if (p.route_step >= p.route.size()) return 0.0f;
        float sum = std::hypot(p.route[p.route_step].x - at.x, p.route[p.route_step].y - at.y);
        for (std::size_t i = p.route_step + 1; i < p.route.size(); ++i) {
            sum += std::hypot(p.route[i].x - p.route[i - 1].x, p.route[i].y - p.route[i - 1].y);
        }
        return sum;
    }

    bool near_taken_target(const ActionProgress& p, const Pose& pose, const Crowd& crowd) const {
        if (!leads_to(p.route, p.action.target) || left_to(p, pose.position) > n_.taken_near_m) return false;
        Pose there = pose;
        there.position = p.action.target;
        return crowd.overlap(there) > 0.0f;
    }

    void footsteps(const ActionInput& in, Vec3 start, ActionResult& out) const {
        if (out.pose.position == start) return;
        const float now = out.progress.elapsed_s / n_.footstep_s;
        if (std::floor(now) == std::floor(now - in.clock.dt() / n_.footstep_s)) return;
        const Stance stance = out.pose.stance;
        const float radius = stance == Stance::Standing    ? n_.run_audible_m
                             : stance == Stance::Crouching ? n_.crouch_audible_m
                                                           : n_.crawl_audible_m;
        out.events.push_back(Sound{SoundKind::Footsteps, out.pose.position, radius});
    }

    // --- Выглянуть ---

    Pose peeking_pose(const Pose& now, Vec3 target) const {
        const auto sees = [&](Vec3 point) -> std::optional<Pose> {
            for (const auto& pose : higher_poses(now)) {
                if (pose && reachable(eye_position(shapes_, *pose), point, n_.look_height_m, RayKind::Sight)) return pose;
            }
            return std::nullopt;
        };
        if (const auto pose = sees(target)) return *pose;
        // Самого места не видно ниоткуда: хотя бы осмотреться в ту сторону.
        const Vec3 delta = target - now.position;
        const float distance = std::hypot(delta.x, delta.y);
        if (distance > near_look_m) {
            if (const auto pose = sees(now.position + delta * (near_look_m / distance))) return *pose;
        }
        return with(now, Stance::Standing, true);
    }

    void peek(const ActionInput& in, ActionResult& out, Stage& stage, const Crowd& crowd) const {
        const Vec3 target = out.progress.action.target;
        const bool facing = face(out, target, in.clock.dt(), crowd);
        if (stage.name == Stage::Prepare) {
            const Pose before = out.pose;
            if (!assume(peeking_pose(out.pose, target), in, out, stage) || !facing) {
                // Поднялся раньше, чем повернулся: исходную позу запомнить до того, как она забудется.
                if (!same_pose(before, out.pose)) stage.count = 1u + static_cast<std::uint32_t>(before.stance);
                return;
            }
            if (stage.count == 0) stage.count = 1u + static_cast<std::uint32_t>(before.stance);
            next_stage(in, out, stage, Stage::Main);
        } else if (stage.name == Stage::Main) {
            if (reached(in_stage(in, out, stage), n_.peek_s)) next_stage(in, out, stage, Stage::After);
        } else if (assume(with(out.pose, static_cast<Stance>(stage.count - 1u), false), in, out, stage)) {
            finish(out);
        }
    }

    // --- Стрельба ---

    float burst_length(const ActionInput& in, const ActionWeapon& weapon) const {
        float mean = weapon.burst_mean * by_trait(n_.undisciplined_burst, in.character.discipline) *
                     std::pow(n_.fear_burst, unit(in.state.fear));
        const auto rounds = static_cast<float>(in.self.loadout.rounds_loaded + in.self.loadout.rounds_spare);
        // Дисциплинированный начинает беречь раньше. Сорвавшийся не бережёт.
        const float saves_from = n_.thrifty_magazines * static_cast<float>(weapon.magazine) * (0.5f + unit(in.character.discipline));
        if (rounds <= saves_from && in.state.fear_stage != FearStage::Apathetic) mean *= n_.thrifty_burst;
        return std::max(mean, 1.0f);
    }

    void shoot(const ActionInput& in, ActionResult& out, Stage& stage, const Crowd& crowd) const {
        const ActionWeapon* weapon = find(out.loadout.weapon, WeaponKind::SmallArm);
        if (!weapon || out.loadout.rounds_loaded <= 0) return fail(out);
        const Vec3 target = out.progress.action.target;
        const float height = aim_height(out.progress.action);
        const bool facing = face(out, target, in.clock.dt(), crowd);
        if (stage.name == Stage::Prepare) {
            std::optional<Pose> wanted;
            for (const auto& pose : higher_poses(out.pose)) {
                if (!pose || !reachable(muzzle_position(shapes_, *pose), target, height, RayKind::Bullet)) continue;
                wanted = pose;
                break;
            }
            if (!wanted) return fail(out);
            if (assume(*wanted, in, out, stage) && facing) next_stage(in, out, stage, Stage::Main);
            return;
        }

        const float aimed = in_stage(in, out, stage) - weapon->aim_s * slowdown(in);
        if (!facing && stage.count > 0) return finish(out);  // цель ушла вбок посреди очереди
        if (stage.count == 0 && (!facing || !reached(aimed, 0.0f))) return;
        // Дальше время идёт от первого выстрела.
        if (stage.count == 0) stage.since = ticks(in, out);
        const Vec3 muzzle = muzzle_position(shapes_, out.pose);
        const auto aim = reachable(muzzle, target, height, RayKind::Bullet);
        if (!aim || length(*aim - muzzle) < 0.01f) return fail(out);  // цель сместилась за укрытие
        Random random = in.random;
        const float go_on = 1.0f - 1.0f / burst_length(in, *weapon);
        const float firing = in_stage(in, out, stage);
        while (reached(firing, static_cast<float>(stage.count) * weapon->shot_interval_s)) {
            out.launches.push_back({in.self.id, out.loadout.weapon, muzzle, *aim, aim_error(in, *weapon)});
            --out.loadout.rounds_loaded;
            ++stage.count;
            const bool more = out.loadout.rounds_loaded > 0 && stage.count < static_cast<std::uint32_t>(weapon->burst_max);
            const std::uint32_t wanted = out.progress.action.rounds;
            if (!more || (wanted > 0 ? stage.count >= wanted : !random.chance(go_on))) return finish(out);
        }
    }

    // --- Руки: перезарядка и перевязка ---

    // Работа в укрытии: спрятался, потом seconds работает. true: закончил.
    bool work(float seconds, Stance stance, const ActionInput& in, ActionResult& out, Stage& stage) const {
        if (stage.name == Stage::Prepare) {
            if (!assume(with(out.pose, stance, false), in, out, stage)) return false;
            next_stage(in, out, stage, Stage::Main);
            stage.since -= stage.count;  // столько шагов уже сделал, пока не сменил позу
            return false;
        }
        return reached(in_stage(in, out, stage), seconds * slowdown(in));
    }
    bool fumbles(const ActionInput& in) const {
        Random random = in.random;
        return random.chance(n_.fumble_chance * stress(in.state));
    }

    void reload(const ActionInput& in, ActionResult& out, Stage& stage) const {
        const ActionWeapon* weapon = find(out.loadout.weapon, WeaponKind::SmallArm);
        if (!weapon) return fail(out);
        const int missing = weapon->magazine - out.loadout.rounds_loaded;
        if (missing <= 0) return finish(out);
        if (out.loadout.rounds_spare <= 0) return fail(out);
        const bool hiding = stage.name == Stage::Prepare;
        const bool ready = work(weapon->reload_s, out.pose.stance, in, out, stage);
        if (hiding && stage.name == Stage::Main) out.events.push_back(Sound{SoundKind::Reload, out.pose.position, n_.reload_audible_m});
        if (!ready) return;
        if (fumbles(in)) return fail(out);
        const int taken = std::min(missing, out.loadout.rounds_spare);
        out.loadout.rounds_loaded += taken;
        out.loadout.rounds_spare -= taken;
        finish(out);
    }

    // Ради перевязки ложится, но не поднимается.
    static Stance bandage_stance(const ActionResult& out) { return std::max(out.pose.stance, out.progress.action.stance); }

    void bandage(const ActionInput& in, ActionResult& out, Stage& stage) const {
        const auto& wounds = in.state.wounds;
        const auto worst = std::max_element(wounds.begin(), wounds.end(), [](const Wound& a, const Wound& b) { return a.bleeding < b.bleeding; });
        if (out.loadout.bandages <= 0 || worst == wounds.end() || worst->bleeding <= 0.0f) return fail(out);
        // Ложится вместе с бинтом. Пока ложится, руки заняты, но сделанное не пропадает.
        const Stance stance = bandage_stance(out);
        if (stage.name == Stage::Main && out.pose.stance != stance) {
            stage.count = ticks(in, out) - stage.since;
            next_stage(in, out, stage, Stage::Prepare);
        }
        if (!work(n_.bandage_s, stance, in, out, stage)) return;
        --out.loadout.bandages;
        if (fumbles(in)) return fail(out);
        out.events.push_back(SelfAid{in.self.id, static_cast<std::uint32_t>(worst - wounds.begin()), std::min(worst->bleeding, n_.bandage_power)});
        finish(out);
    }

    // Раненый рядом лежит сам и ничего не может. Бинт тратит тот, кто помогает.
    void bandage_other(const ActionInput& in, ActionResult& out, Stage& stage) const {
        const Neighbour* patient = nullptr;
        const auto apart = [&](const Neighbour& n) { return std::hypot(n.pose.position.x - out.progress.action.target.x, n.pose.position.y - out.progress.action.target.y); };
        for (const Neighbour& n : in.neighbours) {
            if (n.condition == Condition::Incapacitated && (!patient || apart(n) < apart(*patient))) patient = &n;
        }
        if (!patient || out.loadout.bandages <= 0) return fail(out);
        if (!work(n_.bandage_s, bandage_stance(out), in, out, stage)) return;
        --out.loadout.bandages;
        if (fumbles(in)) return fail(out);
        out.events.push_back(SelfAid{patient->id, worst_wound, n_.bandage_power});
        finish(out);
    }

    // --- Граната ---

    Vec3 hand(const Pose& pose) const { return top_position(shapes_, pose) + Vec3{0.0f, 0.0f, n_.release_m}; }

    // Не упрётся ли бросок в бруствер или стену рядом с бойцом. Дуга та же, что в баллистике.
    bool clears(Vec3 from, Vec3 to, const ActionWeapon& grenade) const {
        const float dx = to.x - from.x, dy = to.y - from.y, dz = to.z - from.z;
        const float distance = std::hypot(dx, dy);
        const float max_speed = std::sqrt(gravity_mps2 * grenade.throw_distance_m);
        float slope = 0.0f, drop = 0.0f;  // высота дуги: slope * x - drop * x^2
        const auto shape = [&](float elevation) {
            slope = std::tan(elevation);
            drop = (slope * distance - dz) / (distance * distance);  // проходит через цель
            if (drop <= 0.0f) return false;
            const float level = std::sqrt(0.5f * gravity_mps2 / drop);
            return level / std::cos(elevation) <= max_speed;
        };
        if (!shape(grenade.throw_elevation_rad) && !shape(pi / 4.0f)) return false;
        constexpr int pieces = 16;
        Vec3 previous = from;
        // Последний кусок не смотрим: там граната и должна встретить землю.
        for (int i = 1; i < pieces; ++i) {
            const float part = static_cast<float>(i) / pieces, x = part * distance;
            const Vec3 point{from.x + dx * part, from.y + dy * part, from.z + slope * x - drop * x * x};
            if (!terrain_.visibility({previous, point, RayKind::Bullet}).visible) return false;
            previous = point;
        }
        return true;
    }

    // Где осколки не достанут: пригнуться, если этого хватает, иначе лечь.
    Pose shelter(const Pose& now, Vec3 burst) const {
        const Pose low = with(now, Stance::Crouching, false);
        const Vec3 from = on_ground(burst) + Vec3{0.0f, 0.0f, n_.look_height_m};
        const bool hidden = !terrain_.visibility({from, top_position(shapes_, low), RayKind::Bullet}).visible;
        return now.stance != Stance::Prone && hidden ? low : with(now, Stance::Prone, false);
    }

    void throw_grenade(const ActionInput& in, ActionResult& out, Stage& stage, const Crowd& crowd) const {
        const Vec3 target = out.progress.action.target;
        if (stage.name == Stage::After) {
            if (assume(shelter(out.pose, target), in, out, stage)) finish(out);
            return;
        }
        const ActionWeapon* grenade = find(out.loadout.grenade, WeaponKind::Grenade);
        if (!grenade || out.loadout.grenades <= 0) return fail(out);
        const float distance = std::hypot(target.x - out.pose.position.x, target.y - out.pose.position.y);
        if (distance < 0.1f || distance > grenade->throw_distance_m) return fail(out);
        const bool facing = face(out, target, in.clock.dt(), crowd);
        if (stage.name == Stage::Prepare) {
            std::optional<Pose> wanted;
            for (const auto& pose : higher_poses(out.pose)) {
                // Лёжа не бросают: в наставлении бросок стоя или с колена.
                if (!pose || pose->stance == Stance::Prone || !clears(hand(*pose), on_ground(target), *grenade)) continue;
                wanted = pose;
                break;
            }
            if (!wanted) return fail(out);
            if (assume(*wanted, in, out, stage) && facing) next_stage(in, out, stage, Stage::Main);
            return;
        }
        if (reached(in_stage(in, out, stage), n_.draw_s * slowdown(in))) out.progress.grenade = GrenadeIn::Hand;
        if (!reached(in_stage(in, out, stage), n_.throw_s * slowdown(in))) return;
        const float error = n_.throw_error_mrad * 0.001f * (1.0f + n_.throw_stress_error * stress(in.state)) *
                            (1.0f + n_.arm_wound_error * wound_burden(in.state, BodyRegion::Arm)) * by_trait(n_.novice_error, in.state.experience);
        out.launches.push_back({in.self.id, out.loadout.grenade, hand(out.pose), on_ground(target), error});
        --out.loadout.grenades;
        out.progress.grenade = GrenadeIn::Air;
        next_stage(in, out, stage, Stage::After);
    }

    const ActionWeapon* find(WeaponId id, WeaponKind kind) const {
        return id.value < weapons_.size() && weapons_[id.value].kind == kind ? &weapons_[id.value] : nullptr;
    }

    static constexpr float near_look_m = 5.0f;

    const Terrain& terrain_;
    const Navigation& navigation_;
    BodyShapes shapes_;
    ActionNumbers n_;
    std::vector<ActionWeapon> weapons_;
};

}  // namespace

std::unique_ptr<Actions> make_actions(const Terrain& terrain, const Navigation& navigation, const Catalog& catalog,
                                      const ParameterTable& numbers) {
    return std::make_unique<Doer>(terrain, navigation, catalog, numbers);
}

}  // namespace callsign
