#include "callsign/squad/squad.hpp"

#include <algorithm>
#include <cmath>
#include <functional>
#include <iterator>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>

#include "callsign/contracts/body_shape.hpp"
#include "callsign/contracts/formulas.hpp"
#include "reports.hpp"

namespace callsign {
namespace {

struct Numbers {
    float voice_m, repeat_s;
    float enemy_confidence, own_near_m, calm_s, aim_keep_m, cover_radius_m;
    float assess_s, assess_experience, pin_s, pin_initiative, quiet_s, bound_s;
    float bound_m, bound_least_m, landing_m, cover_search_m, lane_m;
    float bold_s, lift_m, cover_leave_s;
    float approach_s, soften_s, fire_s, stall_s, leave_losses, shock_s, shock_losses, leave_taken, regain_s, leave_composure, leave_fear, rally_radius_m;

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
        time("bold_s", bold_s);
        metres("lift_m", lift_m);
        time("cover_leave_s", cover_leave_s);
        time("approach_s", approach_s);
        read("soften_s", soften_s, 0.0f, 3600.0f);
        read("fire_s", fire_s, 0.0f, 3600.0f);
        time("stall_s", stall_s);
        read("leave_losses", leave_losses, 0.05f, 1.0f);
        time("shock_s", shock_s);
        read("shock_losses", shock_losses, 1.0f, 100.0f);
        spread("leave_taken", leave_taken);
        time("regain_s", regain_s);
        spread("leave_composure", leave_composure);
        read("leave_fear", leave_fear, 0.0f, 0.95f);
        metres("rally_radius_m", rally_radius_m);
    }
};

// Один взгляд командира на своё отделение. Спрашивать только того, кто командует.
class Commander {
public:
    Commander(const Numbers& numbers, const Terrain& terrain, const Navigation& navigation, const BodyShapes& body, const CommandInput& input)
        : n_(numbers), terrain_(terrain), navigation_(navigation), body_(body), in_(input), goal_(input.squad.task), plan_(input.plan) {
        for (const FighterId id : in_.squad.members) people_.push_back(where_is(id));
    }

    CommandResult command() {
        if (goal_.kind != OrderKind::Take && !in_.squad.rally) return {};
        if (in_.state.fear_stage == FearStage::Apathetic) return {std::move(plan_), {}};
        plan_.spoken = {};
        plan_.told.resize(people_.size());
        const Contact* enemy = nearest_enemy();
        if (enemy) plan_.enemy_known = in_.clock.tick;
        if (in_.squad.rally) lead(enemy);
        else if (is_calm()) advance();
        else fight(enemy);
        return {std::move(plan_), std::move(orders_)};
    }

private:
    float past_s(Tick since) const { return static_cast<float>(in_.clock.tick - since) * in_.clock.dt(); }

    // Пусто: о нём ничего не помнит или знает, что он выбыл.
    std::optional<Vec3> where_is(FighterId id) const {
        if (id == in_.self.id) return in_.self.pose.position;
        const Contact* known = contact_of(in_.knowledge, id);
        if (!known || (known->condition && *known->condition != Condition::Active)) return std::nullopt;
        return known->last_position;
    }

    // Кто шумит, но неизвестно чей, врагом не считается, пока не стреляет в самого командира издали от своих.
    // Своих, чьи выстрелы он слышит сбоку, командир часто помнит второй раз, как неизвестных.
    bool is_foe(const Contact& c) const {
        // В лицо не видел, а там своя группа огня: враг почудился.
        if (!c.subject && in_.squad.helpers_at && flat_distance(c.last_position, *in_.squad.helpers_at) < n_.own_near_m + c.position_error_m) return false;
        if (c.side) return *c.side != in_.self.side;
        return c.fired_at_me && std::ranges::none_of(in_.knowledge.contacts, [&](const Contact& own) {
            return own.side == in_.self.side && flat_distance(own.last_position, c.last_position) < n_.own_near_m + own.position_error_m;
        }) && flat_distance(in_.self.pose.position, c.last_position) >= n_.own_near_m;
    }

    bool is_known_foe(const Contact& c) const {
        return is_foe(c) && c.confidence >= n_.enemy_confidence && (!c.condition || *c.condition == Condition::Active);
    }

    const Contact* nearest_enemy() const { return nearest_enemy(in_.self.pose.position); }
    const Contact* nearest_enemy(Vec3 from) const {
        const Contact* best = nullptr;
        for (const Contact& c : in_.knowledge.contacts) {
            if (!is_known_foe(c)) continue;
            if (!best || flat_distance(c.last_position, from) < flat_distance(best->last_position, from)) best = &c;
        }
        return best;
    }

    bool bullets_near() const {
        return std::ranges::any_of(in_.knowledge.contacts, [&](const Contact& c) { return c.fired_at_me && past_s(*c.fired_at_me) < n_.quiet_s && is_foe(c); });
    }

    bool is_calm() const { return plan_.enemy_known < 0 || past_s(plan_.enemy_known) > n_.calm_s; }

    // --- Бой целиком: подход, огонь, рывки, отход ---

    void lead(const Contact* enemy) {
        if (!plan_.leaving && is_shocked()) regroup();
        if (!plan_.leaving && must_leave()) {
            plan_.leaving = true;
            plan_.signal = Signal::Leave;
            plan_.half.clear();
            enter(SquadPhase::Advance);
        }
        if (plan_.leaving) return leave(enemy);
        switch (goal_.kind) {
            case OrderKind::Take: return attack(enemy);
            case OrderKind::Cover: return support();
            default: return defend();
        }
    }

    // Сначала все разом туда, где их не видно: лежать под огнём и ждать очереди хуже. Огнём прикрывает группа огня.
    // Скрытого места нет: те же рывки, только назад, одни держат огнём, другие уходят.
    void leave(const Contact* enemy) {
        goal_ = {OrderKind::Withdraw, *in_.squad.rally, n_.rally_radius_m, goal_.risk};
        const bool hides = in_.squad.task.kind == OrderKind::Take && !plan_.place.empty();
        if (hides && plan_.half.empty() && !is_gathered() && past_s(plan_.since) < n_.approach_s) {
            for (std::size_t i = 0; i < people_.size(); ++i) tell(i, {OrderKind::Withdraw, plan_.place[i], n_.landing_m, goal_.risk}, OrderReason::Leave);
            return;
        }
        const bool arrived = std::ranges::all_of(people_, [&](const auto& place) { return !place || flat_distance(*place, goal_.place) < 2.0f * n_.rally_radius_m; });
        if (arrived || is_calm()) advance();
        else fight(enemy);
    }

    // Упали один за другим, пока бежали: дальше не поднимет.
    bool is_shocked() {
        const auto lost = static_cast<std::uint8_t>(count_lost());
        if (lost > plan_.lost) {
            if (plan_.lost_at < 0 || past_s(plan_.lost_at) > n_.shock_s) plan_.lost_before = plan_.lost, plan_.lost_at = in_.clock.tick;
            plan_.lost = lost;
        }
        return goal_.kind == OrderKind::Take && plan_.lost_at >= 0 && past_s(plan_.lost_at) <= n_.shock_s && !is_taken() &&
               static_cast<float>(plan_.lost - plan_.lost_before) >= n_.shock_losses;
    }

    // Все назад, где их не видно, и ещё раз сначала: огонь по окопу, потом рывок. Скрытого места нет: уходят совсем, об этом must_leave.
    void regroup() {
        if (plan_.place.empty()) return;
        plan_.lost_before = plan_.lost;
        plan_.half.clear();
        plan_.line.clear();
        plan_.attack_since = -1;
        enter(SquadPhase::Approach);
    }

    std::ptrdiff_t count_lost() const {
        return std::ranges::count_if(in_.squad.members, [&](FighterId id) {
            const Contact* known = contact_of(in_.knowledge, id);
            return known && known->condition && *known->condition != Condition::Active;
        });
    }

    // Выбыло слишком много или атака выдохлась. Хладнокровный держится дольше, испуганный уходит раньше.
    bool must_leave() {
        // Группа огня уходит последней: сначала прикрывает тех, кто отходит.
        if (goal_.kind == OrderKind::Cover && plan_.attack_since >= 0 && past_s(plan_.attack_since) > n_.cover_leave_s) return true;
        if (goal_.risk == RiskLimit::AtAnyCost || (goal_.kind != OrderKind::Take && is_calm())) return false;
        if (is_shocked()) return true;
        const auto lost = count_lost();
        // Уже в окопе: уходить назад по полю хуже, чем держаться.
        const float held = goal_.kind == OrderKind::Take && is_taken() ? n_.leave_taken : 1.0f;
        const float limit = held * n_.leave_losses * factor(in_.character.composure, n_.leave_composure) * (1.0f - n_.leave_fear * in_.state.fear);
        if (goal_.kind == OrderKind::Hold && plan_.attack_since >= 0 && past_s(plan_.attack_since) > n_.regain_s) return true;
        if (static_cast<float>(lost) >= limit * static_cast<float>(people_.size())) return true;
        return goal_.kind == OrderKind::Take && plan_.attack_since >= 0 && past_s(plan_.attack_since) > n_.stall_s && !is_taken();
    }

    bool is_taken() const {
        return std::ranges::any_of(people_, [&](const auto& place) { return place && flat_distance(*place, goal_.place) <= goal_.radius_m; });
    }

    void attack(const Contact* enemy) {
        if (plan_.attack_since < 0 && plan_.phase != SquadPhase::Approach) {
            plan_.place = hidden_places();
            if (!plan_.place.empty()) enter(SquadPhase::Approach);
        }
        if (plan_.phase == SquadPhase::Approach) {
            const bool back = plan_.lost > 0;  // отходят под огнём: остановиться на открытом хуже
            if (!is_gathered() && (back || !bullets_near()) && past_s(plan_.since) < n_.approach_s) {
                for (std::size_t i = 0; i < people_.size(); ++i) tell(i, {back ? OrderKind::Withdraw : OrderKind::Take, plan_.place[i], n_.landing_m, goal_.risk}, back ? OrderReason::Leave : OrderReason::Approach);
                return;
            }
            enter(SquadPhase::Advance);
        }
        if (plan_.attack_since < 0) plan_.attack_since = in_.clock.tick;
        // Собрались, где их не видно: сначала окоп обрабатывает группа огня. Нашли раньше: ждать нечего.
        if (!plan_.place.empty() && plan_.half.empty() && plan_.line.empty() && !bullets_near() && past_s(plan_.attack_since) < n_.soften_s) return;
        // Потом вся атака бьёт с края скрытого места: подниматься, пока враг свободно стреляет, нельзя.
        if (!plan_.place.empty() && plan_.line.empty()) {
            plan_.line = firing_places();
            plan_.since = in_.clock.tick;
        }
        if (!plan_.line.empty() && plan_.half.empty() && past_s(plan_.since) < n_.fire_s) return fire_from(plan_.line);
        fight(enemy);
    }

    bool is_gathered() const {
        for (std::size_t i = 0; i < people_.size(); ++i) {
            if (people_[i] && flat_distance(*people_[i], plan_.place[i]) > 2.0f * n_.landing_m) return false;
        }
        return true;
    }

    // Куда можно дойти так, чтобы враг ни разу не увидел: от своих мест шаг за шагом по скрытой земле.
    // Каждому своё место, первые ближе к цели. Пусто: скрытого пути вперёд нет.
    std::vector<Vec3> hidden_places() {
        constexpr int wide = 8;
        constexpr float step_m = 2.0f;
        locate();
        const int deep = static_cast<int>(along(goal_.place) / step_m);
        const int back = deep / 2, rows = deep + back + 1, columns = 2 * wide + 1;
        const Vec3 ahead = forward(), right{ahead.y, -ahead.x, 0.0f};
        const auto place_of = [&](int row, int column) {
            Vec3 p = plan_.start + ahead * (static_cast<float>(row - back) * step_m) + right * (static_cast<float>(column - wide) * step_m);
            if (terrain_.contains(ground(p))) p.z = terrain_.height_at(ground(p));
            return p;
        };
        std::vector<char> seen(static_cast<std::size_t>(rows * columns), 0);
        std::vector<std::pair<int, int>> reached;
        const auto reach = [&](int row, int column) {
            if (row < 0 || row >= rows || column < 0 || column >= columns) return;
            char& mark = seen[static_cast<std::size_t>(row * columns + column)];
            if (mark) return;
            mark = 1;
            if (is_hidden(place_of(row, column))) reached.push_back({row, column});
        };
        for (const auto& person : people_) {
            if (person) reach(back + static_cast<int>(std::lround(along(*person) / step_m)), wide + static_cast<int>(std::lround(sideways(*person) / step_m)));
        }
        for (std::size_t next = 0; next < reached.size(); ++next) {
            const auto [row, column] = reached[next];
            for (int r = -1; r <= 1; ++r) {
                for (int c = -1; c <= 1; ++c) reach(row + r, column + c);
            }
        }
        if (reached.size() < people_.size()) return {};
        std::ranges::stable_sort(reached, std::greater{}, [](const auto& cell) { return cell.first; });
        std::vector<std::size_t> queue(people_.size());
        for (std::size_t i = 0; i < queue.size(); ++i) queue[i] = i;
        std::ranges::stable_sort(queue, std::greater{}, [&](std::size_t i) { return people_[i] ? along(*people_[i]) : -1000.0f; });
        std::vector<Vec3> places(people_.size());
        for (std::size_t i = 0; i < queue.size(); ++i) places[queue[i]] = place_of(reached[i].first, reached[i].second);
        return places;
    }

    bool is_hidden(Vec3 place, Stance stance = Stance::Standing) const {
        if (!terrain_.contains(ground(place))) return false;
        const Vec3 top = place + Vec3{0.0f, 0.0f, body_.at(stance, false).top_m};
        const auto sees = [&](Vec3 enemy) { return terrain_.visibility({enemy + Vec3{0.0f, 0.0f, body_.at(Stance::Standing, true).eye_m}, top}).visible; };
        return std::ranges::none_of(in_.squad.enemy_places, sees) &&
               std::ranges::none_of(in_.knowledge.contacts, [&](const Contact& c) { return is_known_foe(c) && sees(c.last_position); });
    }

    // Группа огня: каждый бьёт по своему месту. О врагах ничего не знает: по окопам, которые показали до боя.
    void support() {
        if (plan_.place.empty()) plan_.place = firing_places();
        if (in_.signal == Signal::Leave && plan_.attack_since < 0) plan_.attack_since = in_.clock.tick;
        fire_from(plan_.place);
    }

    // Кого из врагов он знает, а никого не знает, так по окопам, которые показали до боя.
    std::vector<Vec3> foes() const {
        std::vector<Vec3> places;
        for (const Contact& c : in_.knowledge.contacts) {
            if (is_known_foe(c)) places.push_back(c.last_position);
        }
        return places.empty() ? in_.squad.enemy_places : places;
    }

    void fire_from(const std::vector<Vec3>& places) {
        std::vector<Vec3> targets = foes();
        // Свои врываются в окоп: бьёт только в стороне от них.
        const auto is_near_own = [&](Vec3 place) { return in_.signal == Signal::Rush && flat_distance(place, goal_.place) < n_.lift_m; };
        std::erase_if(targets, is_near_own);
        for (std::size_t i = 0; i < people_.size(); ++i) {
            const ToldOrder& told = plan_.told[i];
            const bool moving = people_[i] && flat_distance(*people_[i], places[i]) > n_.landing_m && past_s(plan_.since) < n_.approach_s;
            if (moving) {
                tell(i, {OrderKind::Take, places[i], n_.landing_m, goal_.risk}, OrderReason::Approach);
                continue;
            }
            const Vec3 place = is_near_own(told.order.place) ? free_target(i, targets) : target_of(i, targets);
            if (is_near_own(place)) tell(i, {OrderKind::Hold, places[i], n_.landing_m, goal_.risk, place}, OrderReason::WatchThere);
            else tell(i, cover(place), OrderReason::PinEnemy);
        }
    }

    // Куда начал бить, туда и бьёт, пока там есть кого прижимать.
    Vec3 target_of(std::size_t i, const std::vector<Vec3>& targets) const {
        const ToldOrder& told = plan_.told[i];
        const bool keep = told.at >= 0 && told.order.kind == OrderKind::Cover && (targets.empty() || is_enemy_place(told.order.place)) &&
                          people_[i] && !is_on_line(i, *people_[i], told.order.place, where_all_are()) && !spoils_attack(*people_[i], told.order.place);
        return keep ? told.order.place : free_target(i, targets);
    }

    // Откуда группе огня бить. Кому со своего места не видно ни одного окопа, тому командир ищет место рядом.
    std::vector<Vec3> firing_places() const {
        constexpr int reach = 5;
        constexpr float step_m = 2.0f;
        std::vector<Vec3> places = where_all_are();
        std::vector<std::vector<Vec3>> lanes(people_.size());  // кому по каким окопам с его места бить свободно
        // Второй раз: соседи разошлись по новым местам и могли встать друг другу на линию.
        for (std::size_t turn = 0; turn < 2 * people_.size(); ++turn) {
            const std::size_t i = turn % people_.size();
            if (!people_[i]) continue;
            float best = worth_of_fire(i, places[i], places) - harm(i, places[i], places, lanes) - 0.1f * flat_distance(places[i], *people_[i]);
            for (int y = -reach; y <= reach; ++y) {
                for (int x = -reach; x <= reach; ++x) {
                    Vec3 p = *people_[i] + Vec3{static_cast<float>(x) * step_m, static_cast<float>(y) * step_m, 0.0f};
                    if (!terrain_.contains(ground(p))) continue;
                    p.z = terrain_.height_at(ground(p));
                    const float worth = worth_of_fire(i, p, places) - harm(i, p, places, lanes) - 0.1f * flat_distance(p, *people_[i]);
                    if (worth > best) best = worth, places[i] = p;
                }
            }
            lanes[i].clear();
            std::ranges::copy_if(in_.squad.enemy_places, std::back_inserter(lanes[i]), [&](Vec3 enemy) { return !crosses_own(places[i], enemy) && reaches(places[i], enemy); });
        }
        return places;
    }

    // Сколько линий огня соседей он закроет собой, если встанет сюда.
    float harm(std::size_t i, Vec3 from, const std::vector<Vec3>& places, const std::vector<std::vector<Vec3>>& lanes) const {
        float closed = 0.0f;
        for (std::size_t other = 0; other < lanes.size(); ++other) {
            if (other == i) continue;
            for (const Vec3 enemy : lanes[other]) closed += is_between(places[other], enemy, from) ? 1.0f : 0.0f;
        }
        return closed;
    }

    // Сколько окопов оттуда под огнём. Ближе к цели атаки важнее. Двое рядом или друг за другом мешают.
    float worth_of_fire(std::size_t i, Vec3 from, const std::vector<Vec3>& places) const {
        for (std::size_t other = 0; other < places.size(); ++other) {
            if (other != i && flat_distance(places[other], from) < n_.lane_m) return -1.0f;
        }
        float worth = 0.0f;
        for (const Vec3 enemy : in_.squad.enemy_places) {
            const bool free = !is_on_line(i, from, enemy, places) && !crosses_own(from, enemy) && reaches(from, enemy);
            if (free) worth += 1.0f / (1.0f + flat_distance(enemy, goal_.place) / n_.bound_m);
        }
        return worth > 0.0f && is_hidden(from, Stance::Prone) ? worth + 1.0f : worth;  // лёг, и его не видно
    }

    // Место врага, по которому ему отсюда бить ничто не мешает: ни земля, ни деревья, ни спина соседа.
    Vec3 free_target(std::size_t i, const std::vector<Vec3>& foes) const {
        for (std::size_t k = 0; k < foes.size() && people_[i]; ++k) {
            const Vec3 place = foes[(i + k) % foes.size()];
            if (!is_on_line(i, *people_[i], place, where_all_are()) && !spoils_attack(*people_[i], place) && reaches(*people_[i], place)) return place;
        }
        // Никого не видно: хотя бы не через полосу своих.
        for (std::size_t k = 0; k < foes.size() && people_[i]; ++k) {
            const Vec3 place = foes[(i + k) % foes.size()];
            if (!spoils_attack(*people_[i], place)) return place;
        }
        return foes.empty() ? goal_.place : foes[i % foes.size()];
    }

    std::vector<Vec3> where_all_are() const {
        std::vector<Vec3> places;
        for (const auto& person : people_) places.push_back(person.value_or(goal_.place));
        return places;
    }

    // Долетит ли пуля, если поднявшись бить по стоящему там.
    bool reaches(Vec3 from, Vec3 place) const {
        const Vec3 up{0.0f, 0.0f, body_.at(Stance::Standing, true).eye_m};
        return terrain_.visibility({from + up, place + up, RayKind::Bullet}).visible;
    }

    // До условленного времени полоса пуста: бить можно через неё.
    bool spoils_attack(Vec3 from, Vec3 place) const { return past_s(0) > n_.soften_s && crosses_own(from, place); }

    // Линия огня проходит через полосу, по которой пойдут свои.
    bool crosses_own(Vec3 from, Vec3 place) const {
        if (!in_.squad.attack_from) return false;
        constexpr int steps = 20;
        for (int k = 0; k <= steps; ++k) {
            const Vec3 own = *in_.squad.attack_from + (goal_.place - *in_.squad.attack_from) * (static_cast<float>(k) / steps);
            if (flat_distance(own, goal_.place) < n_.lift_m) break;
            const Vec3 way = place - from, to = own - from;
            const float far = std::hypot(way.x, way.y), ahead = (to.x * way.x + to.y * way.y) / far;
            if (ahead > 0.0f && ahead < far + n_.lift_m && std::abs(to.x * way.y - to.y * way.x) / far < n_.lane_m) return true;
        }
        return false;
    }

    bool is_on_line(std::size_t i, Vec3 from, Vec3 place, const std::vector<Vec3>& people) const {
        for (std::size_t other = 0; other < people.size(); ++other) {
            if (other != i && people_[other] && is_between(from, place, people[other])) return true;
        }
        return false;
    }

    // Стоит ли человек на линии огня или вплотную к ней.
    bool is_between(Vec3 from, Vec3 place, Vec3 person) const {
        const Vec3 way = place - from, to = person - from;
        const float far = std::hypot(way.x, way.y);
        return far > 0.0f && to.x * way.x + to.y * way.y > 0.0f && std::abs(to.x * way.y - to.y * way.x) / far < 2.0f * n_.landing_m;
    }

    bool is_enemy_place(Vec3 place) const { return foe_near(place) || std::ranges::find(in_.squad.enemy_places, place) != in_.squad.enemy_places.end(); }

    Order cover(Vec3 place) const {
        Order order{OrderKind::Cover, place, n_.cover_radius_m, goal_.risk};
        if (is_enemy_place(place)) order.watch = place;
        return order;
    }

    // Оборона: каждый держит свой пост, а командир говорит ему, откуда враг.
    void defend() {
        if (plan_.place.empty()) {
            for (const auto& person : people_) plan_.place.push_back(person.value_or(goal_.place));
        }
        // Враг ворвался: кому его видно, бьёт туда. Не выбили за regain_s: отходят.
        const Contact* inside = nullptr;
        for (const Contact& c : in_.knowledge.contacts) {
            const bool here = c.side && is_known_foe(c) && !c.gone_since && !c.still_since && past_s(c.last_noticed) < n_.calm_s && flat_distance(c.last_position, goal_.place) <= n_.lift_m;
            if (here && (!inside || c.last_noticed > inside->last_noticed)) inside = &c;
        }
        if (!inside) plan_.attack_since = -1;
        else if (plan_.attack_since < 0) plan_.attack_since = in_.clock.tick;
        for (std::size_t i = 0; i < people_.size(); ++i) {
            const ToldOrder& told = plan_.told[i];
            if (inside && people_[i] && reaches(*people_[i], inside->last_position)) {
                tell(i, cover(target_of(i, {inside->last_position})), OrderReason::PinEnemy);
                continue;
            }
            std::optional<Vec3> watch;
            if (told.at >= 0 && told.order.watch && foe_near(*told.order.watch)) watch = told.order.watch;
            else if (const Contact* enemy = nearest_enemy(plan_.place[i])) watch = enemy->last_position;
            if (!watch && told.order.kind == OrderKind::Cover) watch = told.order.place;  // выбили: снова на свой пост
            if (watch) tell(i, {OrderKind::Hold, plan_.place[i], goal_.radius_m, goal_.risk, watch}, OrderReason::WatchThere);
        }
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
                aim_at(enemy ? enemy->last_position : enemy_place());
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
            else tell(i, in_.squad.rally ? cover(target_of(i, foes())) : Order{OrderKind::Cover, plan_.aim, n_.cover_radius_m, goal_.risk}, covering);
        }
    }

    // Откуда считать движение: середина между своими.
    void locate() {
        plan_.start = {};
        float count = 0.0f;
        for (const auto& person : people_) {
            if (person) plan_.start = plan_.start + *person, count += 1.0f;
        }
        plan_.start = plan_.start * (1.0f / count);
    }

    // Делит по местам поперёк движения: левые и правые. Полосы раздаёт в том же порядке, чтобы никто не бежал наперерез.
    void split() {
        locate();
        std::vector<std::size_t> row;
        for (std::size_t i = 0; i < people_.size(); ++i) {
            if (people_[i]) row.push_back(i);
        }
        std::ranges::stable_sort(row, {}, [&](std::size_t i) { return sideways(*people_[i]); });
        plan_.half.assign(people_.size(), 0);
        plan_.lane_m.assign(people_.size(), 0.0f);
        for (std::size_t place = 0; place < row.size(); ++place) {
            plan_.half[row[place]] = 2 * place < row.size() ? 0 : 1;
            plan_.lane_m[row[place]] = (static_cast<float>(place) - 0.5f * static_cast<float>(row.size() - 1)) * n_.lane_m;
        }
        plan_.moving = plan_.half[my_index()] == 0 ? 1 : 0;
    }

    std::size_t my_index() const {
        return static_cast<std::size_t>(std::ranges::find(in_.squad.members, in_.self.id) - in_.squad.members.begin());
    }

    // Врага не видел: бьёт по ближнему к цели окопу из тех, что показали.
    Vec3 enemy_place() const {
        const auto& shown = in_.squad.enemy_places;
        if (shown.empty()) return goal_.place;
        return *std::ranges::min_element(shown, {}, [&](Vec3 place) { return flat_distance(place, in_.squad.task.place); });
    }

    void aim_at(Vec3 place) {
        plan_.aim = place;
        plan_.aimed_at = in_.clock.tick;
    }

    // Место врага помнят неточно, оно прыгает, и врагов бывает несколько: пока там кто-то есть, прикрывающие бьют, куда начали.
    bool foe_near_aim() const { return foe_near(plan_.aim); }
    bool foe_near(Vec3 aim) const {
        return std::ranges::any_of(in_.knowledge.contacts, [&](const Contact& c) {
            return is_known_foe(c) && flat_distance(c.last_position, aim) <= n_.aim_keep_m + 2.0f * c.position_error_m;  // названо по такой же неточной памяти
        });
    }

    bool runs(std::size_t i) const {
        return plan_.phase == SquadPhase::Bound && plan_.half[i] == plan_.moving && plan_.told[i].order.kind == goal_.kind;
    }

    // Поднимает людей, когда враг притих. Ждёт этого не вечно: смелый рискнёт раньше. Отходить можно и под огнём.
    bool may_bound() const {
        const float bold = factor(in_.character.initiative, 1.0f / n_.pin_initiative);
        if (past_s(plan_.since) < n_.pin_s * bold) return false;
        return plan_.leaving || (!bullets_near() && (is_enemy_quiet() || past_s(plan_.since) >= n_.bold_s * bold));
    }

    // Никто из врагов, о ком он знает, сейчас не высовывается и не стреляет.
    bool is_enemy_quiet() const {
        return std::ranges::none_of(in_.knowledge.contacts, [&](const Contact& c) { return is_known_foe(c) && !c.still_since && past_s(c.last_noticed) < n_.quiet_s; });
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
            if (!plan_.leaving && flat_distance(plan_.told[i].order.place, goal_.place) < n_.lift_m) plan_.signal = Signal::Rush;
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
        return {goal_.kind, cover_near(landing, from, taken), n_.landing_m, goal_.risk};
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
        const bool same = told.order.kind == order.kind && told.order.place == order.place && told.order.watch == order.watch;
        if (told.at >= 0 && same && past_s(told.at) < n_.repeat_s) return;
        told = {order, in_.clock.tick};
        orders_.push_back({in_.squad.members[i], order, in_.self.pose.position, n_.voice_m, plan_.leaving ? OrderReason::Leave : reason});
    }

    const Numbers& n_;
    const Terrain& terrain_;
    const Navigation& navigation_;
    const BodyShapes& body_;
    const CommandInput& in_;
    Order goal_;
    SquadPlan plan_;
    std::vector<std::optional<Vec3>> people_;  // где каждый, по мнению командира
    std::vector<OrderGiven> orders_;
};

class Squad final : public SquadPart {
public:
    Squad(const Terrain& terrain, const Navigation& navigation, const BodyShapes& body, const ParameterTable& numbers)
        : n_(numbers), reports_(numbers), terrain_(terrain), navigation_(navigation), body_(body) {}

    CommandResult command(const CommandInput& input) const override {
        const std::optional<FighterId> commander = commander_of(reports_, input);
        if (commander == input.self.id) return Commander(n_, terrain_, navigation_, body_, input).command();
        CommandResult result{input.plan, {}};
        if (commander) result.reports = report(reports_, input, *commander, result.plan.spoken);
        return result;
    }

private:
    Numbers n_;
    ReportNumbers reports_;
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
