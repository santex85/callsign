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
#include "picture.hpp"
#include "reports.hpp"

namespace callsign {
namespace {

// Один взгляд командира на своё отделение. Спрашивать только того, кто командует.
class Commander {
public:
    Commander(const SquadNumbers& numbers, const Terrain& terrain, const Navigation& navigation, const BodyShapes& body, const CommandInput& input)
        : n_(numbers), terrain_(terrain), navigation_(navigation), body_(body), in_(input), goal_(input.squad.task), plan_(input.plan), pic_(numbers, terrain, input) {
        for (const Picture::Man& man : pic_.men) people_.push_back(man.place);
    }

    CommandResult command() {
        if (goal_.kind != OrderKind::Take && !in_.squad.rally) return {};
        if (in_.state.fear_stage == FearStage::Apathetic) return {std::move(plan_), {}};
        plan_.spoken = {};
        plan_.told.resize(people_.size());
        plan_.tried.resize(people_.size());
        watch_fire();
        const Contact* enemy = nearest_enemy();
        if (enemy) plan_.enemy_known = in_.clock.tick;
        if (in_.squad.rally) lead(enemy);
        else if (is_calm()) advance();
        else fight(enemy);
        return {std::move(plan_), std::move(orders_)};
    }

private:
    static constexpr std::uint8_t moves_after = 2;       // столько неудач подряд, и боец меняет место
    static constexpr std::uint8_t busy_with_aid = 255;  // дошёл до раненого

    float past_s(Tick since) const { return static_cast<float>(in_.clock.tick - since) * in_.clock.dt(); }

    bool is_known_foe(const Contact& c) const { return pic_.is_known_foe(c); }
    bool bullets_near() const { return pic_.bullets_near(); }

    const Contact* nearest_enemy() const { return nearest_enemy(in_.self.pose.position); }
    const Contact* nearest_enemy(Vec3 from) const {
        const Contact* best = nullptr;
        for (const Contact& c : in_.knowledge.contacts) {
            if (!is_known_foe(c)) continue;
            if (!best || flat_distance(c.last_position, from) < flat_distance(best->last_position, from)) best = &c;
        }
        return best;
    }

    bool is_calm() const { return plan_.enemy_known < 0 || past_s(plan_.enemy_known) > n_.calm_s; }

    // --- Бой целиком: подход, огонь, рывки, отход ---

    void lead(const Contact* enemy) {
        if (plan_.phase == SquadPhase::Settled) return guard(n_.near_m, OrderReason::Settle);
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
        const bool hides = in_.squad.task.kind == OrderKind::Take && !plan_.place.empty() && plan_.half.empty();
        if (hides && !is_gathered() && past_s(plan_.since) < n_.approach_s) {
            for (std::size_t i = 0; i < people_.size(); ++i) tell(i, {OrderKind::Withdraw, plan_.place[i], n_.landing_m, goal_.risk}, OrderReason::Leave);
            return;
        }
        plan_.place.clear();  // дошли до скрытого места: дальше назад не возвращаются
        const bool arrived = std::ranges::all_of(people_, [&](const auto& place) { return !place || flat_distance(*place, goal_.place) < 2.0f * n_.rally_radius_m; });
        if (arrived) settle();
        else if (is_calm() || is_out_of_sight()) advance();
        else fight(enemy);
    }

    // Никого из своих враг не видит: рывки ни к чему, уходят все вместе.
    bool is_out_of_sight() const {
        return std::ranges::all_of(people_, [&](const auto& place) { return !place || is_hidden(*place, Stance::Crouching); });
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

    // Дошли все, кто цел: пока хоть один на открытом, закрепляться рано.
    bool is_held() const {
        return is_taken() && std::ranges::all_of(people_, [&](const auto& place) { return !place || flat_distance(*place, goal_.place) <= n_.lift_m; });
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
        if (is_held() && is_quiet_at(goal_.place, n_.lift_m, n_.settle_s)) return settle();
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

    // Куда бить: сначала, где враг подаёт признаки жизни и никто его не прижимает. Никого не знает: по показанным окопам.
    std::vector<Vec3> foes() const {
        std::vector<Picture::Danger> order;
        std::ranges::copy_if(pic_.dangers, std::back_inserter(order), [](const Picture::Danger& d) { return d.known; });
        if (order.empty()) return in_.squad.enemy_places;
        std::ranges::stable_sort(order, {}, [&](const Picture::Danger& d) { return std::pair(is_under_fire(d), d.alive_s); });
        std::vector<Vec3> places;
        for (const Picture::Danger& d : order) places.push_back(d.place);
        return places;
    }

    // Бьёт ли туда кто-нибудь из своих на самом деле, а не только по приказу.
    bool is_under_fire(const Picture::Danger& d) const {
        for (std::size_t i = 0; i < people_.size(); ++i) {
            const Order& order = plan_.told[i].order;
            if (people_[i] && order.kind == OrderKind::Cover && flat_distance(order.place, d.place) <= n_.aim_keep_m && pic_.men[i].quiet_s < n_.press_s) return true;
        }
        return in_.squad.helpers_at && in_.signal != Signal::Leave && reaches(*in_.squad.helpers_at, d.place);
    }

    // Кому приказано бить, а он молчит: оттуда не видно, прижат или мешает сосед. Такому дают другое дело.
    void watch_fire() {
        for (std::size_t i = 0; i < people_.size(); ++i) {
            ToldOrder& told = plan_.told[i];
            if (pic_.men[i].quiet_s < n_.fail_s) plan_.tried[i] = 0;
            else if (told.order.kind == OrderKind::Cover && told.since >= 0 && past_s(told.since) > n_.fail_s * (1.0f + plan_.tried[i]) && plan_.tried[i] < 200) ++plan_.tried[i], told.at = -1;
        }
    }

    // Отсюда не достаёт: ищет место рядом, откуда достанет, а лёжа или пригнувшись его не видно.
    std::optional<Vec3> better_place(std::size_t i, const std::vector<Vec3>& targets, Stance hidden) const {
        constexpr int reach = 6;
        constexpr float step_m = 2.0f;
        const std::vector<Vec3> all = where_all_are();
        std::optional<Vec3> best;
        float least_m = 0.0f;
        for (int y = -reach; y <= reach; ++y) {
            for (int x = -reach; x <= reach; ++x) {
                Vec3 p = *people_[i] + Vec3{static_cast<float>(x) * step_m, static_cast<float>(y) * step_m, 0.0f};
                const float metres = flat_distance(p, *people_[i]);
                if (metres <= 2.0f * n_.landing_m || (best && metres >= least_m) || !terrain_.contains(ground(p))) continue;
                p.z = terrain_.height_at(ground(p));
                const auto crowded = [&](std::size_t other) { return other != i && people_[other] && flat_distance(all[other], p) < n_.landing_m * 2.0f; };
                bool free = true;
                for (std::size_t other = 0; other < all.size() && free; ++other) free = !crowded(other);
                if (!free || !is_hidden(p, hidden)) continue;
                const bool fires = std::ranges::any_of(targets, [&](Vec3 t) { return !is_on_line(i, p, t, all) && !spoils_attack(p, t) && reaches(p, t); });
                if (fires) best = p, least_m = metres;
            }
        }
        return best;
    }

    void fire_from(std::vector<Vec3>& places) {
        std::vector<Vec3> targets = foes();
        // Свои врываются в окоп: бьёт только в стороне от них.
        const auto is_near_own = [&](Vec3 place) { return in_.signal == Signal::Rush && flat_distance(place, goal_.place) < n_.lift_m; };
        std::erase_if(targets, is_near_own);
        for (std::size_t i = 0; i < people_.size(); ++i) {
            const ToldOrder& told = plan_.told[i];
            if (people_[i] && pic_.men[i].low_ammo) {
                tell(i, {OrderKind::Hold, places[i], n_.landing_m, goal_.risk, target_of(i, targets)}, OrderReason::SaveAmmo);
                continue;
            }
            bool moved = false;
            if (people_[i] && plan_.tried[i] == moves_after && told.order.kind == OrderKind::Cover) {
                if (const auto better = better_place(i, targets, Stance::Prone)) {
                    places[i] = *better;
                    moved = true;
                    plan_.since = in_.clock.tick;
                }
                ++plan_.tried[i];
            }
            const bool moving = people_[i] && flat_distance(*people_[i], places[i]) > n_.landing_m * (told.order.kind == OrderKind::Cover && !moved ? 3.0f : 1.0f) && past_s(plan_.since) < n_.approach_s;
            if (moving) {
                tell(i, {OrderKind::Take, places[i], n_.landing_m, goal_.risk}, told.order.kind == OrderKind::Cover ? OrderReason::NewPlace : OrderReason::Approach);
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
                          people_[i] && !spoils_attack(*people_[i], told.order.place);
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
        return worth > 0.0f && is_hidden(from, Stance::Prone) ? worth + static_cast<float>(in_.squad.enemy_places.size()) : worth;  // лёг, и его не видно: важнее лишнего окопа
    }

    // Место врага, по которому ему отсюда бить ничто не мешает: ни земля, ни деревья, ни спина соседа.
    // Сначала туда, куда меньше всего бьют другие. Куда только что не смог, туда в последнюю очередь.
    Vec3 free_target(std::size_t i, const std::vector<Vec3>& foes) const {
        if (foes.empty() || !people_[i]) return goal_.place;
        const auto cost = [&](Vec3 place) {
            int busy = 0;
            for (std::size_t other = 0; other < people_.size(); ++other) {
                const Order& order = plan_.told[other].order;
                busy += other != i && people_[other] && order.kind == OrderKind::Cover && flat_distance(order.place, place) <= n_.aim_keep_m ? 1 : 0;
            }
            const bool failed = plan_.tried[i] > 0 && flat_distance(plan_.told[i].order.place, place) <= n_.aim_keep_m;
            const bool free = !is_on_line(i, *people_[i], place, where_all_are()) && reaches(*people_[i], place);
            return busy + (failed ? 50 : 0) + (free ? 0 : 100) + (spoils_attack(*people_[i], place) ? 1000 : 0);
        };
        return *std::ranges::min_element(foes, {}, cost);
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
            if (ahead > 0.0f && ahead < far + n_.lift_m && std::abs(to.x * way.y - to.y * way.x) / far < 2.0f * n_.lane_m) return true;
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
        const float far = std::hypot(way.x, way.y), ahead = far > 0.0f ? (to.x * way.x + to.y * way.y) / far : 0.0f;
        // Вровень с ним, в том же окопе, не мешает. Чем дальше вперёд, тем шире надо брать.
        return ahead > 0.0f && std::abs(to.x * way.y - to.y * way.x) / far < std::min(ahead, n_.landing_m);
    }

    bool is_enemy_place(Vec3 place) const { return foe_near(place) || std::ranges::find(in_.squad.enemy_places, place) != in_.squad.enemy_places.end(); }

    Order cover(Vec3 place) const {
        Order order{OrderKind::Cover, place, n_.cover_radius_m, goal_.risk};
        if (is_enemy_place(place)) order.watch = place;
        return order;
    }

    // --- Держать место: оборона, взятый окоп, место сбора ---

    void defend() {
        if (plan_.place.empty()) {
            for (const auto& person : people_) plan_.place.push_back(person.value_or(goal_.place));
        }
        // Враг ворвался и не выбит за regain_s: отходят.
        const bool inside = !is_quiet_at(goal_.place, n_.lift_m, n_.calm_s);
        if (!inside) plan_.attack_since = -1;
        else if (plan_.attack_since < 0) plan_.attack_since = in_.clock.tick;
        guard(1000.0f, OrderReason::Sector);
    }

    // Бой стих: взяли окоп или отошли. Каждый занимает место, где его не видно, и смотрит за своим подходом.
    void settle() {
        enter(SquadPhase::Settled);
        plan_.half.clear();
        plan_.line.clear();
        plan_.leaving = false;
        plan_.sector.clear();
        plan_.place = where_all_are();
        for (std::size_t i = 0; i < people_.size(); ++i) {
            if (people_[i] && !is_hidden(*people_[i], Stance::Crouching)) plan_.place[i] = shelter_near(i).value_or(*people_[i]);
        }
    }

    std::optional<Vec3> shelter_near(std::size_t i) const {
        constexpr int reach = 5;
        constexpr float step_m = 2.0f;
        std::optional<Vec3> best;
        float least_m = 0.0f;
        for (int y = -reach; y <= reach; ++y) {
            for (int x = -reach; x <= reach; ++x) {
                Vec3 p = *people_[i] + Vec3{static_cast<float>(x) * step_m, static_cast<float>(y) * step_m, 0.0f};
                const float metres = flat_distance(p, *people_[i]);
                if ((best && metres >= least_m) || !terrain_.contains(ground(p))) continue;
                p.z = terrain_.height_at(ground(p));
                const bool taken = std::ranges::any_of(plan_.place, [&](Vec3 other) { return flat_distance(other, p) < n_.landing_m; });
                if (!taken && is_hidden(p, Stance::Crouching)) best = p, least_m = metres;
            }
        }
        return best;
    }

    bool is_quiet_at(Vec3 place, float radius_m, float seconds) const {
        return std::ranges::none_of(pic_.dangers, [&](const Picture::Danger& d) { return d.known && d.alive_s < seconds && flat_distance(d.place, place) <= radius_m; });
    }

    // Один порядок для всех: раненым помощь, по главной угрозе общий огонь, остальные держат секторы, дыры закрывают соседи.
    void guard(float fire_from_m, OrderReason calm) {
        share_sectors();
        fill_gap();
        help_fallen();
        const std::optional<Vec3> threat = main_threat(fire_from_m);
        for (std::size_t i = 0; i < people_.size(); ++i) {
            if (!people_[i] || (plan_.patient && plan_.helper == in_.squad.members[i])) continue;
            const bool fires = threat && !pic_.men[i].low_ammo && flat_distance(*people_[i], plan_.place[i]) <= post_m() && !is_last_watcher(i, *threat);
            if (fires && plan_.tried[i] == moves_after) {
                if (const auto better = better_place(i, {*threat}, Stance::Crouching)) {
                    plan_.place[i] = *better;
                    tell(i, {OrderKind::Hold, *better, n_.landing_m, goal_.risk, *threat}, OrderReason::NewPlace);
                }
                ++plan_.tried[i];
                continue;
            }
            const bool can = fires && plan_.tried[i] == 0 && !is_on_line(i, *people_[i], *threat, where_all_are()) && reaches(*people_[i], *threat);
            if (can) tell(i, cover(*threat), OrderReason::MainThreat);
            else tell(i, {OrderKind::Hold, plan_.place[i], post_m(), goal_.risk, watch_of(i)}, pic_.men[i].low_ammo ? OrderReason::SaveAmmo : calm);
        }
    }

    // В обороне место это кусок окопа, после боя точка.
    float post_m() const { return goal_.kind == OrderKind::Hold ? goal_.radius_m : 2.0f * n_.landing_m; }

    // Подходы, которые изучили до боя, а нападавшему это показанные окопы.
    std::vector<Vec3> approaches() const { return in_.squad.approaches.empty() ? in_.squad.enemy_places : in_.squad.approaches; }

    // Каждому подходу поровну глаз, и тем, кому оттуда видно. Меняет, только когда людей стало меньше.
    void share_sectors() {
        const std::vector<Vec3> ways = approaches();
        const auto lost = static_cast<std::uint8_t>(std::ranges::count_if(people_, [](const auto& place) { return !place; }));
        if (ways.empty() || (!plan_.sector.empty() && lost == plan_.sector_lost)) return;
        plan_.sector_lost = lost;
        plan_.sector.assign(people_.size(), 0);
        std::vector<float> load(ways.size(), 0.0f);
        for (std::size_t i = 0; i < people_.size(); ++i) {
            if (!people_[i]) continue;
            std::size_t best = 0;
            float least = 1e9f;
            for (std::size_t k = 0; k < ways.size(); ++k) {
                const float cost = load[k] + flat_distance(ways[k], plan_.place[i]) / n_.near_m + (reaches(plan_.place[i], ways[k]) ? 0.0f : 2.0f);
                if (cost < least) least = cost, best = k;
            }
            plan_.sector[i] = static_cast<std::uint8_t>(best);
            load[best] += 1.0f;
        }
    }

    std::size_t sector_of(Vec3 place) const {
        const std::vector<Vec3> ways = approaches();
        return static_cast<std::size_t>(std::ranges::min_element(ways, {}, [&](Vec3 way) { return flat_distance(way, place); }) - ways.begin());
    }

    // Уйдёт на общий огонь, и за его подходом смотреть станет некому. Если враг там же, он и так туда смотрит.
    bool is_last_watcher(std::size_t i, Vec3 threat) const {
        if (plan_.sector.empty() || sector_of(threat) == plan_.sector[i]) return false;
        for (std::size_t other = 0; other < people_.size(); ++other) {
            if (other != i && people_[other] && plan_.sector[other] == plan_.sector[i] && (other > i || plan_.told[other].order.kind != OrderKind::Cover)) return false;
        }
        return true;
    }

    // Куда ему смотреть: на врага в своём секторе, а нет его, на сам подход.
    std::optional<Vec3> watch_of(std::size_t i) const {
        if (plan_.sector.empty()) return std::nullopt;
        const Picture::Danger* best = nullptr;
        for (const Picture::Danger& d : pic_.dangers) {
            if (d.known && d.alive_s < n_.lively_s && sector_of(d.place) == plan_.sector[i] && (!best || d.alive_s < best->alive_s)) best = &d;
        }
        const std::optional<Vec3>& told = plan_.told[i].order.watch;
        if (best && told && flat_distance(*told, best->place) <= 2.0f * n_.aim_keep_m) return told;
        return best ? best->place : approaches()[plan_.sector[i]];
    }

    // Слышит, что бьют, а откуда точно, не знает: огонь по подходу, который там рядом. Ни одного рядом нет: стрелять некуда.
    std::optional<Vec3> place_to_hit(const Picture::Danger& d) const {
        if (d.error_m <= n_.aim_error_m) return d.place;
        for (const Vec3 way : in_.squad.approaches) {
            if (flat_distance(way, d.place) <= std::min(d.error_m, n_.lift_m)) return way;
        }
        return std::nullopt;
    }

    // Самый опасный: близко к нашим, свежий, и рядом с ним другие. Пока жив прежний, цель не меняет.
    std::optional<Vec3> main_threat(float fire_from_m) {
        std::optional<Vec3> best;
        float most = 0.0f;
        for (const Picture::Danger& d : pic_.dangers) {
            const std::optional<Vec3> place = place_to_hit(d);
            if (!d.known || d.alive_s > n_.calm_s || !place) continue;
            float near_m = 1e9f, others = 0.0f;
            for (const auto& person : people_) {
                if (person) near_m = std::min(near_m, flat_distance(*person, *place));
            }
            if (near_m > fire_from_m) continue;
            for (const Picture::Danger& other : pic_.dangers) others += other.known && other.alive_s < n_.calm_s && flat_distance(other.place, d.place) < n_.lift_m ? 1.0f : 0.0f;
            const float kept = flat_distance(plan_.aim, *place) <= 2.0f * n_.aim_keep_m ? 1.5f : 1.0f;
            const float worth = kept * (1.0f + 0.3f * others) / (1.0f + near_m / n_.bound_m);
            if (worth > most) most = worth, best = place;
        }
        if (best) aim_at(*best);
        return best;
    }

    // За подходом никто не видит, а с места выбывшего было видно: туда встаёт ближайший из тех, кого есть кем заменить.
    void fill_gap() {
        if (plan_.sector.empty()) return;
        for (const Vec3 way : approaches()) {
            const auto sees = [&](std::size_t i) { return reaches(plan_.place[i], way); };
            std::optional<std::size_t> empty, nearest;
            bool watched = false;
            for (std::size_t i = 0; i < people_.size(); ++i) {
                if (people_[i]) watched = watched || sees(i);
                else if (sees(i)) empty = i;
            }
            if (watched || !empty) continue;
            for (std::size_t i = 0; i < people_.size(); ++i) {
                if (people_[i] && (!nearest || flat_distance(plan_.place[i], plan_.place[*empty]) < flat_distance(plan_.place[*nearest], plan_.place[*empty]))) nearest = i;
            }
            if (!nearest) return;
            plan_.place[*nearest] = plan_.place[*empty];
            tell(*nearest, {OrderKind::Hold, plan_.place[*nearest], n_.landing_m, goal_.risk, way}, OrderReason::Replace);
            return;
        }
    }

    // --- Раненые ---

    std::size_t index_of(FighterId id) const { return static_cast<std::size_t>(std::ranges::find(in_.squad.members, id) - in_.squad.members.begin()); }

    // К раненому не посылает под пули: сначала там должно стихнуть. Один помогает одному.
    void help_fallen() {
        if (plan_.patient) {
            const std::size_t patient = index_of(*plan_.patient), helper = index_of(plan_.helper);
            const auto& lies = pic_.men[patient].fallen;
            const bool came = lies && people_[helper] && flat_distance(*people_[helper], *lies) <= n_.landing_m;
            if (!came && lies && people_[helper] && past_s(plan_.help_since) < n_.approach_s) return send_help(helper, *lies);
            if (came && plan_.tried[helper] != busy_with_aid) plan_.help_since = in_.clock.tick, plan_.tried[helper] = busy_with_aid;
            if (came && past_s(plan_.help_since) < n_.aid_s) return send_help(helper, *lies);
            if (people_[helper]) plan_.tried[helper] = 0;
            plan_.helped.push_back(*plan_.patient);  // помощник упал там же: второго туда не пошлёт
            plan_.patient.reset();
        }
        for (std::size_t i = 0; i < people_.size(); ++i) {
            const auto& lies = pic_.men[i].fallen;
            if (!lies || std::ranges::find(plan_.helped, in_.squad.members[i]) != plan_.helped.end() || !is_safe(*lies)) continue;
            const auto helper = helper_for(*lies);
            if (!helper) return;
            plan_.patient = in_.squad.members[i];
            plan_.helper = in_.squad.members[*helper];
            plan_.help_since = in_.clock.tick;
            return send_help(*helper, *lies);
        }
    }

    void send_help(std::size_t helper, Vec3 place) { tell(helper, {OrderKind::Rescue, place, 0.75f * n_.landing_m, goal_.risk}, OrderReason::Aid); }

    // Лежащего там не видно ни с одного места, где враг может быть. Окоп, который так и не взяли, опасен, даже если молчит. Заботливый командир ждёт тишины меньше.
    bool is_safe(Vec3 place) const {
        const float wait_s = n_.settle_s * factor(in_.character.care, 1.0f / n_.pin_initiative);
        const Vec3 top = place + Vec3{0.0f, 0.0f, body_.at(Stance::Crouching, false).top_m};
        return std::ranges::none_of(pic_.dangers, [&](const Picture::Danger& d) {
            const bool ours = is_taken() || goal_.kind == OrderKind::Hold;
            const bool quiet = ours && d.alive_s >= wait_s;
            return !quiet && terrain_.visibility({d.place + Vec3{0.0f, 0.0f, body_.at(Stance::Standing, true).eye_m}, top}).visible;
        });
    }

    // Медик, если он близко, иначе ближайший. Командир сам не идёт, и последнего не посылает.
    std::optional<std::size_t> helper_for(Vec3 place) const {
        std::optional<std::size_t> best;
        float least_m = 2.0f * n_.near_m;
        for (std::size_t i = 0; i < people_.size(); ++i) {
            if (!people_[i] || in_.squad.members[i] == in_.self.id) continue;
            const float metres = flat_distance(*people_[i], place) * (in_.squad.medic == in_.squad.members[i] ? 0.5f : 1.0f);
            if (metres < least_m) least_m = metres, best = i;
        }
        return best;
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

    // Поднимает людей, только когда прижаты все, кто видит их дорогу. Инициативному хватает тишины короче. Отходить можно и под огнём.
    bool may_bound() const {
        const float patience = factor(in_.character.initiative, 1.0f / n_.pin_initiative);
        if (past_s(plan_.since) < n_.pin_s * patience) return false;
        if (plan_.leaving) return true;
        return !bullets_near() && (!in_.squad.rally || std::ranges::none_of(pic_.dangers, [&](const Picture::Danger& d) { return !is_pinned(d, patience) && sees_way(d); }));
    }

    // Знакомый давно молчит: выбит или ушёл. Про показанный окоп, который молчит с начала, ничего не известно: его тоже держать под огнём. Недавно шевелился: должен молчать под нашим огнём не меньше, чем длится рывок.
    bool is_pinned(const Picture::Danger& d, float patience) const {
        return (d.known && d.alive_s > n_.lively_s) || (d.alive_s > n_.bound_s * patience && is_under_fire(d));
    }

    bool sees_way(const Picture::Danger& d) const {
        const Vec3 eye = d.place + Vec3{0.0f, 0.0f, body_.at(Stance::Standing, true).eye_m};
        for (std::size_t i = 0; i < people_.size(); ++i) {
            if (!people_[i] || plan_.half[i] != plan_.moving) continue;
            for (const float metres : {0.0f, 0.5f * n_.bound_m, n_.bound_m}) {
                Vec3 p = *people_[i] + forward() * metres;
                if (!terrain_.contains(ground(p))) continue;
                p.z = terrain_.height_at(ground(p)) + body_.at(Stance::Standing, false).top_m;
                if (terrain_.visibility({eye, p}).visible) return true;
            }
        }
        return false;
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

    // Сказал и дал время сделать: слова, которые меняются каждую секунду, никто не выполнит.
    bool is_settling(const ToldOrder& told) const {
        return (told.order.kind == OrderKind::Cover || told.order.kind == OrderKind::Hold) && told.since >= 0 && past_s(told.since) < n_.repeat_s;
    }

    bool is_urgent(OrderReason reason) const {
        switch (reason) {
            case OrderReason::PinEnemy:
            case OrderReason::CoverBound:
            case OrderReason::MainThreat:
            case OrderReason::Sector:
            case OrderReason::Settle:
            case OrderReason::SaveAmmo: return plan_.leaving;
            default: return true;
        }
    }

    // Говорит, только если приказ изменился или прошлый пора повторить.
    void tell(std::size_t i, const Order& order, OrderReason reason) {
        ToldOrder& told = plan_.told[i];
        if (!people_[i]) return;
        const bool same = told.order.kind == order.kind && told.order.place == order.place && told.order.watch == order.watch;
        if (told.at >= 0 && same && past_s(told.at) < n_.repeat_s) return;
        if (!same && is_settling(told) && !is_urgent(reason)) return;
        told = {order, in_.clock.tick, same && told.since >= 0 ? told.since : in_.clock.tick};
        orders_.push_back({in_.squad.members[i], order, in_.self.pose.position, n_.voice_m, plan_.leaving ? OrderReason::Leave : reason});
    }

    const SquadNumbers& n_;
    const Terrain& terrain_;
    const Navigation& navigation_;
    const BodyShapes& body_;
    const CommandInput& in_;
    Order goal_;
    SquadPlan plan_;
    Picture pic_;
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
    SquadNumbers n_;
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
