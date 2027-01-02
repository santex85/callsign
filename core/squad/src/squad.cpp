#include "callsign/squad/squad.hpp"

#include <algorithm>
#include <cmath>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>

#include "callsign/contracts/body_shape.hpp"
#include "callsign/contracts/formulas.hpp"

namespace callsign {
namespace {

struct Numbers {
    float voice_m, repeat_s, silence_s, heir_s;
    float enemy_confidence, own_near_m, calm_s, aim_keep_m, cover_radius_m;
    float assess_s, assess_experience, pin_s, pin_initiative, quiet_s, bound_s;
    float bound_m, bound_least_m, landing_m, cover_search_m, lane_m;

    explicit Numbers(const ParameterTable& table) {
        const auto read = [&](const char* name, float& into, float min, float max) {
            into = static_cast<float>(table.at(name).value);
            if (!(into >= min && into <= max)) throw std::invalid_argument(std::string("отделение: не подходит ") + name);
        };
        const auto metres = [&](const char* name, float& into) { read(name, into, 0.1f, 1000.0f); };
        const auto time = [&](const char* name, float& into) { read(name, into, 0.1f, 3600.0f); };
        const auto spread = [&](const char* name, float& into) { read(name, into, 1.0f, 10.0f); };
        metres("voice_m", voice_m);
        time("repeat_s", repeat_s);
        time("silence_s", silence_s);
        time("heir_s", heir_s);
        if (silence_s <= repeat_s) throw std::invalid_argument("отделение: silence_s должно быть больше repeat_s, иначе живого командира сочтут пропавшим");
        read("enemy_confidence", enemy_confidence, 0.01f, 1.0f);
        metres("own_near_m", own_near_m);
        time("calm_s", calm_s);
        metres("aim_keep_m", aim_keep_m);
        metres("cover_radius_m", cover_radius_m);
        time("assess_s", assess_s);
        spread("assess_experience", assess_experience);
        time("pin_s", pin_s);
        spread("pin_initiative", pin_initiative);
        time("quiet_s", quiet_s);
        time("bound_s", bound_s);
        metres("bound_m", bound_m);
        metres("bound_least_m", bound_least_m);
        metres("landing_m", landing_m);
        metres("cover_search_m", cover_search_m);
        metres("lane_m", lane_m);
    }
};

float flat_distance(Vec3 a, Vec3 b) { return std::hypot(a.x - b.x, a.y - b.y); }

// Один взгляд командира на своё отделение.
class Commander {
public:
    Commander(const Numbers& numbers, const Terrain& terrain, const Navigation& navigation, const BodyShapes& body, const CommandInput& input)
        : n_(numbers), terrain_(terrain), navigation_(navigation), body_(body), in_(input), goal_(input.squad.task), plan_(input.plan) {
        for (const FighterId id : in_.squad.members) people_.push_back(where_is(id));
    }

    CommandResult command() {
        // Остальные задачи никто не ведёт, поэтому и молчание там ничего не значит.
        if (goal_.kind != OrderKind::Take) return {};
        if (in_.state.fear_stage == FearStage::Apathetic) return {std::move(plan_), {}};
        const std::optional<TookCommand> took = find_leader();
        if (plan_.leader != my_index()) {
            SquadPlan nothing;  // услышал старшего: свой план бросает
            nothing.leader = plan_.leader;
            nothing.leader_since = plan_.leader_since;
            nothing.leader_heard = plan_.leader_heard;
            return {std::move(nothing), {}};
        }
        plan_.told.resize(people_.size());
        const Contact* enemy = nearest_enemy();
        if (enemy) plan_.enemy_known = in_.clock.tick;
        if (plan_.enemy_known < 0 || past_s(plan_.enemy_known) > n_.calm_s) advance();
        else fight(enemy);
        return {std::move(plan_), std::move(orders_), took};
    }

private:
    float past_s(Tick since) const { return static_cast<float>(in_.clock.tick - since) * in_.clock.dt(); }

    const Contact* contact_of(FighterId id) const {
        const auto& all = in_.knowledge.contacts;
        const auto found = std::ranges::find_if(all, [&](const Contact& c) { return c.subject == id; });
        return found == all.end() ? nullptr : &*found;
    }

    // Пусто: о нём ничего не помнит или знает, что он выбыл.
    std::optional<Vec3> where_is(FighterId id) const {
        if (id == in_.self.id) return in_.self.pose.position;
        const Contact* known = contact_of(id);
        if (!known || (known->condition && *known->condition != Condition::Active)) return std::nullopt;
        return known->last_position;
    }

    // --- Кто командует ---

    // Командует старший, которого боец ещё не списал. Списанный, кого он снова услышал, опять командир.
    // Возвращает, кого сменил, если только что решил командовать сам.
    std::optional<TookCommand> find_leader() {
        const std::size_t me = my_index();
        if (in_.voice.at > plan_.leader_since) {
            const std::size_t speaker = index_of(in_.voice.speaker);
            if (speaker < me) {  // младшему, который не знает, что старший жив, не подчиняется
                plan_.leader = static_cast<std::uint32_t>(speaker);
                plan_.leader_since = in_.voice.at;
                plan_.leader_heard = true;
            }
        }
        std::optional<TookCommand> took;
        while (plan_.leader < me) {
            const FighterId senior = in_.squad.members[plan_.leader];
            const std::optional<CommanderLost> why = lost(senior);
            if (!why) return std::nullopt;
            if (!took) took = {senior, *why};
            ++plan_.leader;
            plan_.leader_since = in_.clock.tick;  // следующему даёт время подать голос
            plan_.leader_heard = false;
        }
        return took;
    }

    // Не видно его и он недавно говорил: для бойца он жив.
    std::optional<CommanderLost> lost(FighterId senior) const {
        const Contact* known = contact_of(senior);
        if (known && known->condition && *known->condition != Condition::Active) return CommanderLost::SeenFallen;
        // Кто ни разу не командовал при нём, тот не замолчал.
        if (plan_.leader_since > 0 && past_s(plan_.leader_since) > (plan_.leader_heard ? n_.silence_s : n_.heir_s)) return CommanderLost::Silent;
        return std::nullopt;
    }

    // Кто шумит, но неизвестно чей, врагом не считается, пока не стреляет в самого командира издали от своих.
    // Своих, чьи выстрелы он слышит сбоку, командир часто помнит второй раз, как неизвестных.
    bool is_foe(const Contact& c) const {
        if (c.side) return *c.side != in_.self.side;
        return c.fired_at_me && std::ranges::none_of(in_.knowledge.contacts, [&](const Contact& own) {
            return own.side == in_.self.side && flat_distance(own.last_position, c.last_position) < n_.own_near_m + own.position_error_m;
        }) && flat_distance(in_.self.pose.position, c.last_position) >= n_.own_near_m;
    }

    bool is_known_foe(const Contact& c) const {
        return is_foe(c) && c.confidence >= n_.enemy_confidence && (!c.condition || *c.condition == Condition::Active);
    }

    const Contact* nearest_enemy() const {
        const Contact* best = nullptr;
        for (const Contact& c : in_.knowledge.contacts) {
            if (!is_known_foe(c)) continue;
            if (!best || flat_distance(c.last_position, in_.self.pose.position) < flat_distance(best->last_position, in_.self.pose.position)) best = &c;
        }
        return best;
    }

    bool bullets_near() const {
        return std::ranges::any_of(in_.knowledge.contacts, [&](const Contact& c) { return c.fired_at_me && past_s(*c.fired_at_me) < n_.quiet_s && is_foe(c); });
    }

    // --- План ---

    void enter(SquadPhase phase) {
        plan_.phase = phase;
        plan_.since = in_.clock.tick;
    }

    void advance() {
        if (plan_.phase != SquadPhase::Advance) enter(SquadPhase::Advance);
        plan_.half.clear();
        for (std::size_t i = 0; i < people_.size(); ++i) tell(i, goal_, OrderReason::NoEnemyKnown);
    }

    void fight(const Contact* enemy) {
        if (plan_.phase == SquadPhase::Advance) {
            if (plan_.half.empty()) {  // только что узнал о враге
                split();
                aim_at(enemy ? enemy->last_position : goal_.place);
                plan_.since = in_.clock.tick;
            }
            if (past_s(plan_.since) < n_.assess_s * factor(in_.state.experience, 1.0f / n_.assess_experience)) return;
            enter(SquadPhase::Cover);
        }
        if (enemy && past_s(plan_.aimed_at) >= n_.repeat_s && !foe_near_aim()) aim_at(enemy->last_position);
        if (plan_.phase == SquadPhase::Cover && may_bound()) {
            enter(SquadPhase::Bound);
            send_half();
        } else if (plan_.phase == SquadPhase::Bound && bound_is_over()) {
            enter(SquadPhase::Cover);
            plan_.moving = plan_.moving == 0 ? 1 : 0;
        }
        const OrderReason covering = plan_.phase == SquadPhase::Bound ? OrderReason::CoverBound : OrderReason::PinEnemy;
        for (std::size_t i = 0; i < people_.size(); ++i) {
            if (runs(i)) tell(i, plan_.told[i].order, OrderReason::EnemyQuiet);
            else tell(i, {OrderKind::Cover, plan_.aim, n_.cover_radius_m, goal_.risk}, covering);
        }
    }

    // Делит по местам поперёк движения: левые и правые. Полосы раздаёт в том же порядке, чтобы никто не бежал наперерез.
    void split() {
        plan_.start = {};
        std::vector<std::size_t> row;
        for (std::size_t i = 0; i < people_.size(); ++i) {
            if (!people_[i]) continue;
            row.push_back(i);
            plan_.start = plan_.start + *people_[i];
        }
        plan_.start = plan_.start * (1.0f / static_cast<float>(row.size()));
        std::ranges::stable_sort(row, {}, [&](std::size_t i) { return sideways(*people_[i]); });
        plan_.half.assign(people_.size(), 0);
        plan_.lane_m.assign(people_.size(), 0.0f);
        for (std::size_t place = 0; place < row.size(); ++place) {
            plan_.half[row[place]] = 2 * place < row.size() ? 0 : 1;
            plan_.lane_m[row[place]] = (static_cast<float>(place) - 0.5f * static_cast<float>(row.size() - 1)) * n_.lane_m;
        }
        plan_.moving = plan_.half[my_index()] == 0 ? 1 : 0;
    }

    std::size_t index_of(FighterId id) const {
        return static_cast<std::size_t>(std::ranges::find(in_.squad.members, id) - in_.squad.members.begin());
    }
    std::size_t my_index() const { return index_of(in_.self.id); }

    void aim_at(Vec3 place) {
        plan_.aim = place;
        plan_.aimed_at = in_.clock.tick;
    }

    // Место врага помнят неточно, оно прыгает, и врагов бывает несколько: пока там кто-то есть, прикрывающие бьют, куда начали.
    bool foe_near_aim() const {
        return std::ranges::any_of(in_.knowledge.contacts, [&](const Contact& c) {
            return is_known_foe(c) && flat_distance(c.last_position, plan_.aim) <= n_.aim_keep_m + 2.0f * c.position_error_m;  // названо по такой же неточной памяти
        });
    }

    bool runs(std::size_t i) const {
        return plan_.phase == SquadPhase::Bound && plan_.half[i] == plan_.moving && plan_.told[i].order.kind == OrderKind::Take;
    }

    bool may_bound() const {
        return past_s(plan_.since) >= n_.pin_s * factor(in_.character.initiative, 1.0f / n_.pin_initiative) && !bullets_near();
    }

    bool bound_is_over() const {
        if (past_s(plan_.since) >= n_.bound_s) return true;
        for (std::size_t i = 0; i < people_.size(); ++i) {
            if (!people_[i] || !runs(i)) continue;
            const Order& order = plan_.told[i].order;
            if (flat_distance(*people_[i], order.place) > std::max(order.radius_m, n_.landing_m)) return false;
        }
        return true;
    }

    // --- Рывок ---

    Vec3 forward() const {
        const Vec3 way = goal_.place - plan_.start;
        const float metres = std::hypot(way.x, way.y);
        return metres > 0.0f ? Vec3{way.x / metres, way.y / metres, 0.0f} : Vec3{1.0f, 0.0f, 0.0f};
    }
    float along(Vec3 place) const { return dot(place - plan_.start, forward()); }
    float sideways(Vec3 place) const {
        const Vec3 ahead = forward();
        return dot(place - plan_.start, Vec3{ahead.y, -ahead.x, 0.0f});
    }

    void send_half() {
        std::vector<Vec3> taken;
        for (std::size_t i = 0; i < people_.size(); ++i) {
            if (plan_.half[i] != plan_.moving) continue;
            plan_.told[i] = {};
            if (!people_[i] || flat_distance(*people_[i], goal_.place) <= goal_.radius_m) continue;  // кто дошёл, прикрывает
            plan_.told[i] = {bound_of(i, *people_[i], taken), -1};
            taken.push_back(plan_.told[i].order.place);
        }
    }

    // Последний рывок прямо в назначенное место, остальные по своей полосе, к укрытию, если оно рядом.
    Order bound_of(std::size_t i, Vec3 from, const std::vector<Vec3>& taken) const {
        if (flat_distance(from, goal_.place) <= n_.bound_m + goal_.radius_m) return goal_;
        const Vec3 ahead = forward();
        const Vec3 right{ahead.y, -ahead.x, 0.0f};
        // На свою полосу выходит постепенно: рывок вбок вперёд не ведёт.
        const float shift = std::clamp(plan_.lane_m[i] - sideways(from), -n_.lane_m, n_.lane_m);
        Vec3 landing = from + ahead * n_.bound_m + right * shift;
        if (!terrain_.contains(ground(landing))) landing = from + ahead * n_.bound_m;
        if (!terrain_.contains(ground(landing))) return goal_;
        landing.z = terrain_.height_at(ground(landing));
        return {OrderKind::Take, cover_near(landing, from, taken), n_.landing_m, goal_.risk};
    }

    Vec3 cover_near(Vec3 landing, Vec3 from, const std::vector<Vec3>& taken) const {
        if (in_.knowledge.threats.empty()) return landing;
        constexpr std::uint32_t few = 8;
        const std::vector<CoverSpot> spots = navigation_.find_cover({landing, eye_position(body_, in_.self.pose), in_.knowledge.familiar,
                                                                     in_.knowledge.threats, n_.cover_search_m, few});
        for (const CoverSpot& spot : spots) {
            const bool free = std::ranges::none_of(taken, [&](Vec3 other) { return flat_distance(other, spot.position) < n_.landing_m; });
            if (free && along(spot.position) - along(from) >= n_.bound_least_m) return spot.position;
        }
        return landing;
    }

    // --- Голос ---

    // Говорит, только если приказ изменился или прошлый пора повторить.
    void tell(std::size_t i, const Order& order, OrderReason reason) {
        ToldOrder& told = plan_.told[i];
        if (!people_[i]) return;
        const bool same = told.order.kind == order.kind && told.order.place == order.place;
        if (told.at >= 0 && same && past_s(told.at) < n_.repeat_s) return;
        told = {order, in_.clock.tick};
        orders_.push_back({in_.squad.members[i], order, in_.self.pose.position, n_.voice_m, reason});
    }

    const Numbers& n_;
    const Terrain& terrain_;
    const Navigation& navigation_;
    const BodyShapes& body_;
    const CommandInput& in_;
    const Order& goal_;
    SquadPlan plan_;
    std::vector<std::optional<Vec3>> people_;  // где каждый, по мнению командира
    std::vector<OrderGiven> orders_;
};

class Squad final : public SquadPart {
public:
    Squad(const Terrain& terrain, const Navigation& navigation, const BodyShapes& body, const ParameterTable& numbers)
        : n_(numbers), terrain_(terrain), navigation_(navigation), body_(body) {}

    CommandResult command(const CommandInput& input) const override { return Commander(n_, terrain_, navigation_, body_, input).command(); }

private:
    Numbers n_;
    const Terrain& terrain_;
    const Navigation& navigation_;
    BodyShapes body_;
};

}  // namespace

std::unique_ptr<SquadPart> make_squad(const Terrain& terrain, const Navigation& navigation, const BodyShapes& body,
                                      const ParameterTable& numbers) {
    return std::make_unique<Squad>(terrain, navigation, body, numbers);
}

}  // namespace callsign
