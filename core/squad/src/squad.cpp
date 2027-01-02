#include "callsign/squad/squad.hpp"

#include <algorithm>
#include <cmath>
#include <functional>
#include <iterator>
#include <optional>
#include <stdexcept>
#include <string>
#include <tuple>
#include <utility>

#include "callsign/contracts/body_shape.hpp"
#include "callsign/contracts/formulas.hpp"
#include "picture.hpp"
#include "reports.hpp"
#include "trench.hpp"

namespace callsign {
namespace {

// Один взгляд командира на своё отделение. Спрашивать только того, кто командует.
class Commander {
public:
    Commander(const SquadNumbers& numbers, const Terrain& terrain, const Navigation& navigation, const BodyShapes& body, const CommandInput& input)
        : n_(numbers), terrain_(terrain), navigation_(navigation), body_(body), in_(input), goal_(input.squad.task), plan_(input.plan), pic_(numbers, terrain, input), me_(outlook(input.character, input.state)) {
        for (const Picture::Man& man : pic_.men) people_.push_back(man.place);
        if (plan_.way >= 0) aim_for_way();
    }

    CommandResult command() {
        if (goal_.kind != OrderKind::Take && !in_.squad.rally) return {};
        if (in_.state.fear_stage == FearStage::Apathetic) return {std::move(plan_), {}};
        plan_.spoken = {};
        plan_.told.resize(people_.size());
        plan_.tried.resize(people_.size());
        watch_fire();
        pass_asked();
        note_wires();
        say_where_own();
        note_worked();
        const Contact* enemy = nearest_enemy();
        if (enemy) plan_.enemy_known = in_.clock.tick;
        if (in_.squad.rally) lead(enemy);
        else if (is_calm()) advance();
        else fight(enemy);
        say_where_own();
        return {std::move(plan_), std::move(orders_)};
    }

private:
    // --- Что велел игрок. Одному командир передаёт задачу, нескольким раздаёт, кто что делает. Остальными распоряжается сам ---

    bool is_asked(std::size_t i) const { return i < plan_.asked.size() && plan_.asked[i].at >= 0 && !plan_.asked[i].done; }

    void pass_asked() {
        if (in_.asked.empty()) return;
        plan_.asked.resize(people_.size());
        std::vector<std::size_t> fresh;
        for (std::size_t i = 0; i < people_.size(); ++i) {
            if (plan_.asked[i].at != in_.asked[i].at) take_wish(i), fresh.push_back(i);
        }
        for (const std::size_t i : fresh) {
            if (is_asked(i) && team_of(i).front() == i) share_task(team_of(i));
        }
        if (!fresh.empty()) watch_anew();
        for (std::size_t i = 0; i < people_.size(); ++i) {
            if (is_asked(i) && people_[i]) follow_wish(i);
        }
    }

    // Одна задача на всех: велено в один миг, одно и то же, в одном месте.
    std::vector<std::size_t> team_of(std::size_t i) const {
        const StandingAsk& task = in_.asked[i];
        std::vector<std::size_t> team;
        for (std::size_t other = 0; other < plan_.asked.size(); ++other) {
            const StandingAsk& its = in_.asked[other];
            if (is_asked(other) && people_[other] && its.at == task.at && its.ask.kind == task.ask.kind && its.ask.place == task.ask.place) team.push_back(other);
        }
        return team;
    }

    // Делит, как в своём бою: одни идут, другие держат огнём тех, кому их видно. К раненому идёт один.
    void share_task(std::vector<std::size_t> team) {
        const PlayerAsked& wish = in_.asked[team.front()].ask;
        if (wish.kind == OrderKind::Cover) return share_fire(team);
        if (wish.kind == OrderKind::Hold || team.size() < 2) return;
        std::size_t go = 1;
        if (wish.kind == OrderKind::Rescue) {
            const auto helper = helper_for(plan_.asked[team.front()].order.place, [&](std::size_t i) { return std::ranges::find(team, i) != team.end(); });
            if (helper) std::iter_swap(team.begin(), std::ranges::find(team, *helper));
        } else {
            // Огнём остаются держать те, у кого он сильнее, и командир: оттуда видно всех.
            std::ranges::stable_sort(team, {}, [&](std::size_t i) { return std::tuple(!pic_.men[i].low_ammo, i == my_index(), firepower(i), flat_distance(*people_[i], plan_.asked[i].order.place)); });
            go = std::clamp<std::size_t>(static_cast<std::size_t>(std::lround(static_cast<float>(team.size()) / 2.0f * boldness(me_))), 1, team.size());
        }
        const auto stay = team.begin() + static_cast<std::ptrdiff_t>(go);
        const std::vector<Vec3> foes = foes_seeing({team.begin(), stay});
        std::vector<Vec3> busy;
        for (auto i = stay; i != team.end(); ++i) {
            const auto target = free_shot(*i, foes, busy);
            if (target) busy.push_back(*target), plan_.asked[*i].order = asked_cover(*target, wish.risk);
            else if (wish.kind == OrderKind::Rescue) let_go(*i);  // прикрывать не от кого, второй там не нужен
        }
    }

    // Каждому свой враг из тех, кто рядом с показанным местом. Кому отсюда не достать, сначала перейдёт туда, откуда достанет.
    void share_fire(const std::vector<std::size_t>& team) {
        std::vector<Vec3> foes, busy;
        for (const Picture::Danger& d : pic_.dangers) {
            const auto place = place_to_hit(d);
            if (team.size() > 1 && d.known && d.alive_s < n_.lively_s && place && flat_distance(*place, plan_.asked[team.front()].order.place) < n_.lift_m) foes.push_back(*place);
        }
        for (const std::size_t i : team) {
            Order& order = plan_.asked[i].order;
            if (const auto target = free_shot(i, foes, busy)) {
                busy.push_back(*target);
                order = asked_cover(*target, order.risk);
            } else if (!reaches(*people_[i], order.place)) {
                if (const auto better = better_place(i, {order.place}, Stance::Prone)) order = {OrderKind::Take, *better, n_.landing_m, order.risk};
            }
        }
    }

    // Кто из врагов увидит идущих по дороге.
    std::vector<Vec3> foes_seeing(const std::vector<std::size_t>& goers) const {
        std::vector<Vec3> foes;
        for (const Picture::Danger& d : pic_.dangers) {
            const auto place = place_to_hit(d);
            if (!d.known || d.alive_s >= n_.lively_s || !place) continue;
            if (std::ranges::any_of(goers, [&](std::size_t i) { return sees_walk(d, *people_[i], plan_.asked[i].order.place); })) foes.push_back(*place);
        }
        return foes;
    }

    bool sees_walk(const Picture::Danger& d, Vec3 from, Vec3 to) const {
        const float metres = flat_distance(from, to);
        for (float at = check_m; at < metres; at += check_m) {
            if (sees(d, from + (to - from) * (at / metres))) return true;
        }
        return sees(d, to);
    }

    // Враг, по которому ему отсюда ничто не мешает бить, сначала тот, кем заняты меньше всего.
    std::optional<Vec3> free_shot(std::size_t i, const std::vector<Vec3>& foes, const std::vector<Vec3>& busy) const {
        std::optional<Vec3> best;
        long least = 0;
        if (pic_.men[i].low_ammo) return best;
        for (const Vec3 foe : foes) {
            const long on_it = std::ranges::count_if(busy, [&](Vec3 place) { return flat_distance(place, foe) <= n_.aim_keep_m; });
            if ((best && on_it >= least) || !reaches(*people_[i], foe) || is_on_line(i, *people_[i], foe, where_all_are())) continue;
            best = foe;
            least = on_it;
        }
        return best;
    }

    Order asked_cover(Vec3 place, RiskLimit risk) const { return {OrderKind::Cover, place, n_.cover_radius_m, risk, place}; }

    // Игрок переставил людей: за какими подходами кто смотрит, командир решает заново.
    void watch_anew() {
        if (plan_.sector.empty()) return;
        for (std::size_t i = 0; i < people_.size(); ++i) {
            if (is_asked(i) && people_[i] && plan_.asked[i].order.kind != OrderKind::Cover) plan_.place[i] = plan_.asked[i].order.place;
        }
        plan_.sector.clear();
        share_sectors();
    }

    // Временная часть общей задачи кончилась: прошли те, кого прикрывал, занял место для огня, или упал тот, кто шёл к раненому.
    bool is_turn_over(std::size_t i) const {
        const AskedOrder& wish = plan_.asked[i];
        const OrderKind task = in_.asked[i].ask.kind;
        if (wish.order.kind == task || wish.order.kind == OrderKind::Hold) return false;
        if (task == OrderKind::Cover) return wish.there >= 0 || past_s(wish.at) > n_.approach_s;
        const auto is_going = [&](std::size_t other) { return plan_.asked[other].order.kind == task && (task == OrderKind::Rescue || plan_.asked[other].there < 0); };
        return std::ranges::none_of(team_of(i), is_going) || (task != OrderKind::Rescue && past_s(wish.at) > n_.approach_s);
    }

    void take_wish(std::size_t i) {
        const StandingAsk& wish = in_.asked[i];
        if (is_asked(i)) let_go(i);
        plan_.asked[i] = {wish.at, {}, -1, wish.ask.kind == OrderKind::None || !people_[i]};
        if (plan_.asked[i].done) return;
        plan_.asked[i].order = order_from(i, wish.ask);
        if (!plan_.half.empty()) plan_.half[i] = 0;
        if (plan_.patient && plan_.helper == in_.squad.members[i]) plan_.patient.reset();
    }

    // Снова распоряжается им сам: в обороне возвращает на место.
    void let_go(std::size_t i) {
        plan_.asked[i].done = true;
        plan_.told[i] = {};
        if (i < plan_.home.size()) plan_.place[i] = plan_.home[i];
    }

    void follow_wish(std::size_t i) {
        AskedOrder& wish = plan_.asked[i];
        Order& order = wish.order;
        if (is_turn_over(i)) order = order_from(i, in_.asked[i].ask), wish.there = -1;
        if (order.kind != OrderKind::Cover && wish.there < 0 && flat_distance(*people_[i], order.place) <= std::max(order.radius_m, n_.landing_m)) wish.there = in_.clock.tick;
        if (order.kind == OrderKind::Rescue && wish.there >= 0 && past_s(wish.there) > n_.aid_s) {
            for (const std::size_t other : team_of(i)) let_go(other);
            return;
        }
        // Отошёл: держится там и сам находит, где рядом укрыться.
        if (order.kind == OrderKind::Withdraw && wish.there >= 0) order = {OrderKind::Hold, order.place, n_.rally_radius_m, order.risk};
        if (order.kind != OrderKind::Cover && i < plan_.place.size()) plan_.place[i] = order.place;
        // Куда смотреть, подскажет вместе с повтором, а не каждую секунду.
        if (order.kind == OrderKind::Hold && (plan_.told[i].at < 0 || past_s(plan_.told[i].at) >= n_.repeat_s)) order.watch = watch_of(i);
        say(i, order, OrderReason::Player);
    }

    // Игрок показал место приблизительно: в окопе или за бугром рядом, и двоих в одну точку не ставит.
    Order order_from(std::size_t i, const PlayerAsked& wish) const {
        const Vec3 place{wish.place.x, wish.place.y, terrain_.height_at(ground(wish.place))};
        const auto near = [&](Vec3 to) {
            const bool into_trench = !in_.squad.trench.empty() && trench().nearest(to).off_m < n_.landing_m;
            return spot_near(*people_[i], to, asked_places(i), into_trench);
        };
        switch (wish.kind) {
            case OrderKind::Cover: return asked_cover(place, wish.risk);
            case OrderKind::Rescue: return {OrderKind::Rescue, fallen_near(place).value_or(place), 0.75f * n_.landing_m, wish.risk};
            case OrderKind::Withdraw: return {OrderKind::Withdraw, near(in_.squad.rally.value_or(place)), n_.landing_m, wish.risk};
            default: return {wish.kind, near(place), n_.landing_m, wish.risk};
        }
    }

    // Куда игрок уже послал остальных.
    std::vector<Vec3> asked_places(std::size_t i) const {
        std::vector<Vec3> places;
        for (std::size_t other = 0; other < plan_.asked.size(); ++other) {
            if (other != i && is_asked(other) && plan_.asked[other].order.kind != OrderKind::Cover) places.push_back(plan_.asked[other].order.place);
        }
        return places;
    }

    // Кто из своих лежит ближе всего к этому месту.
    std::optional<Vec3> fallen_near(Vec3 place) const {
        std::optional<Vec3> best;
        for (const Picture::Man& man : pic_.men) {
            if (man.fallen && flat_distance(*man.fallen, place) < n_.lift_m && (!best || flat_distance(*man.fallen, place) < flat_distance(*best, place))) best = *man.fallen;
        }
        return best;
    }

    bool is_sent_to(Vec3 fallen) const {
        for (std::size_t i = 0; i < plan_.asked.size(); ++i) {
            if (is_asked(i) && plan_.asked[i].order.kind == OrderKind::Rescue && flat_distance(plan_.asked[i].order.place, fallen) < n_.landing_m) return true;
        }
        return false;
    }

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
        if (!plan_.leaving && is_shocked()) plan_.way >= 0 ? fail_way(false) : regroup();
        if (!plan_.leaving && must_leave(me_)) {
            plan_.why = why([&](const Outlook& who) { return must_leave(who); });
            plan_.leaving = true;
            plan_.signal = Signal::Leave;
            plan_.half.clear();
            plan_.way = -1;
            plan_.idea = DefenceIdea::HoldPlaces;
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
        return was_shocked(me_);
    }

    // Один удар отнял половину того, что он готов потерять за весь бой.
    bool was_shocked(const Outlook& who) const {
        return goal_.kind == OrderKind::Take && plan_.lost_at >= 0 && past_s(plan_.lost_at) <= n_.shock_s && !is_taken() &&
               static_cast<float>(plan_.lost - plan_.lost_before) >= std::max(2.0f, 0.5f * bearable_losses(who) * static_cast<float>(people_.size()));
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

    // Выбыло слишком много или атака выдохлась.
    bool must_leave(const Outlook& who) const {
        // Группа огня уходит последней: сначала прикрывает тех, кто отходит.
        if (goal_.kind == OrderKind::Cover && plan_.attack_since >= 0 && past_s(plan_.attack_since) > n_.cover_leave_s) return true;
        if (goal_.risk == RiskLimit::AtAnyCost || (goal_.kind != OrderKind::Take && is_calm())) return false;
        if (goal_.kind == OrderKind::Hold && !in_.squad.trench.empty()) return cannot_hold(who);
        if (was_shocked(who)) return true;
        const auto lost = count_lost();
        // Уже в окопе: уходить назад по полю хуже, чем держаться.
        const float limit = bearable_losses(who) * (goal_.kind == OrderKind::Take && is_taken() ? n_.leave_taken : 1.0f);
        if (goal_.kind == OrderKind::Hold && plan_.attack_since >= 0 && past_s(plan_.attack_since) > n_.regain_s) return true;
        if (static_cast<float>(lost) >= limit * static_cast<float>(people_.size())) return true;
        if (goal_.kind != OrderKind::Take || is_taken()) return false;
        if (in_.squad.ways.empty()) return plan_.attack_since >= 0 && past_s(plan_.attack_since) > n_.stall_s;
        // Конец атаки: все подходы попробовали или стрелять почти нечем.
        const auto dry = std::ranges::count_if(pic_.men, [](const Picture::Man& man) { return man.place && man.low_ammo; });
        const auto able = std::ranges::count_if(people_, [](const auto& place) { return place.has_value(); });
        return tried_all_ways() || 2 * dry > able;
    }

    float bearable_losses(const Outlook& who) const { return n_.leave_losses * boldness(who); }

    bool is_taken() const {
        return std::ranges::any_of(people_, [&](const auto& place) { return place && flat_distance(*place, goal_.place) <= goal_.radius_m; });
    }

    // Дошли все, кто цел: пока хоть один на открытом, закрепляться рано.
    bool is_held() const {
        return is_taken() && std::ranges::all_of(people_, [&](const auto& place) { return !place || flat_distance(*place, goal_.place) <= n_.lift_m; });
    }

    // --- Каков он сам ---

    // Во сколько раз он смелее среднего: на столько готов терять больше, ждать меньше и посылать больше людей.
    float boldness(const Outlook& who) const { return factor(who.daring, n_.trait_spread); }

    // До скольких решений из all он додумается. Средний знает все, а новичку и растерянному в голову приходит только очевидное.
    static std::size_t ideas_of(const Outlook& who, std::size_t all) {
        return std::min(all, 1 + static_cast<std::size_t>(std::lround(2.0f * who.grasp * static_cast<float>(all - 1))));
    }

    // Почему выбрал так: что из его качеств изменило выбор по сравнению со средним человеком.
    template <class Choose>
    Why why(const Choose& choose) const {
        const Outlook average;
        const auto mine = choose(me_);
        if (mine == choose(average)) return {};
        FighterState fresh;
        fresh.experience = in_.state.experience;
        const Outlook born = outlook(in_.born ? *in_.born : in_.character, fresh), lived = outlook(in_.character, fresh);
        if (choose(born) != mine) {
            if (choose(lived) != mine || in_.state.influences.empty()) return {Motive::Afraid};
            return {Motive::Lived, std::ranges::max_element(in_.state.influences, {}, [](const Influence& i) { return std::abs(weight_of(i)); })->kind};
        }
        if (choose({born.daring, average.grasp}) != choose(average)) return {born.daring > average.daring ? Motive::Bold : Motive::Cautious};
        return {born.grasp > average.grasp ? Motive::Veteran : Motive::Novice};
    }

    // --- Замысел атаки: каким подходом идти, кому держать огнём ---

    const std::vector<Vec3>& way() const { return in_.squad.ways[static_cast<std::size_t>(plan_.way)]; }
    void aim_for_way() { goal_.place = plan_.stops.empty() ? way().back() : plan_.stops.back(), goal_.radius_m = 2.0f * n_.landing_m; }
    bool tried_all_ways() const { return plan_.way < 0 && plan_.failed.size() == in_.squad.ways.size() && std::ranges::all_of(plan_.failed, [](auto f) { return f != 0; }); }
    static constexpr std::uint8_t going = 1, joining = 2;  // plan_.half, когда часть идёт, а часть держит огнём
    bool goes(std::size_t i) const { return (plan_.way >= 0 || plan_.idea == DefenceIdea::ThrowOut) && !plan_.half.empty() && plan_.half[i] == going; }
    bool joins(std::size_t i) const { return plan_.way >= 0 && !plan_.half.empty() && plan_.half[i] == joining; }

    // Насколько подход опасен, по тому, что командир знает сейчас: сколько метров на виду и у кого. Прижатый и давно молчащий почти не в счёт.
    float cost_of(Vec3 from, const std::vector<Vec3>& way) const { return cost_of(from, way, me_); }
    float cost_of(Vec3 from, const std::vector<Vec3>& way, const Outlook& who) const {
        const float bold = boldness(who);
        float cost = 0.0f;
        for (const Vec3 to : way) {
            const float metres = flat_distance(from, to);
            for (const Tripwire& wire : plan_.wires) cost += distance_to_way(wire.from, from, to) < n_.lift_m ? n_.wire_cost / bold : 0.0f;
            for (float at = check_m; at <= metres; at += check_m) {
                const Vec3 p = from + (to - from) * (at / metres);
                cost += check_m * (n_.way_length_cost * bold + exposure(p, who) / bold);
            }
            from = to;
        }
        return cost;
    }

    static constexpr float check_m = 5.0f;  // через столько метров проверяет дорогу

    // Насколько опасно стоять здесь, по мнению такого человека: кто это место видит, жив ли он и далеко ли.
    // Где точно не знает, смелый видит шанс, а осторожный опасность.
    float exposure(Vec3 p) const { return exposure(p, me_); }
    float exposure(Vec3 p, const Outlook& who) const {
        const float bold = boldness(who);
        float sum = 0.0f;
        for (const Picture::Danger& d : pic_.dangers) {
            if (!sees(d, p)) continue;
            const float doubt = d.known && d.alive_s < n_.lively_s ? 1.0f : d.known ? 0.1f : 0.5f;
            sum += std::pow(is_pinned(d, 1.0f / bold) ? 0.2f : doubt, bold) / (1.0f + flat_distance(d.place, p) / n_.near_m);
        }
        return sum;
    }

    bool sees(const Picture::Danger& d, Vec3 p) const {
        if (!terrain_.contains(ground(p)) || flat_distance(d.place, p) > n_.sight_m) return false;
        // По окопу и по дну лощины идут пригнувшись.
        p.z = terrain_.height_at(ground(p));
        p.z += body_.at(p.z < d.place.z + trench_m ? Stance::Crouching : Stance::Standing, false).top_m;
        return terrain_.visibility({d.place + Vec3{0.0f, 0.0f, body_.at(Stance::Standing, true).eye_m}, p}).visible;
    }

    static constexpr float trench_m = 0.3f;  // настолько выше дна ещё окоп

    // Какой подход выбрал бы такой человек: из тех, до которых додумался, самый дешёвый на его взгляд. -1: все уже пробовали.
    std::int8_t best_way(const Outlook& who) const {
        std::vector<std::size_t> open;
        for (std::size_t k = 0; k < in_.squad.ways.size(); ++k) {
            if (!plan_.failed[k]) open.push_back(k);
        }
        const auto length_of = [&](std::size_t k) {
            float metres = 0.0f;
            Vec3 from = plan_.start;
            for (const Vec3 to : in_.squad.ways[k]) metres += flat_distance(from, to), from = to;
            return metres;
        };
        std::ranges::stable_sort(open, {}, length_of);  // самый короткий приходит в голову первым
        open.resize(std::min(open.size(), ideas_of(who, in_.squad.ways.size())));
        const auto cost = [&](std::size_t k) { return cost_of(plan_.start, in_.squad.ways[k], who) + trap_fear(in_.squad.ways[k], who); };
        const auto best = std::ranges::min_element(open, {}, cost);
        return best == open.end() ? std::int8_t{-1} : static_cast<std::int8_t>(*best);
    }

    // Опытный знает: подход, где к самому окопу можно подойти невидимым, обороняющийся заминировал.
    float trap_fear(const std::vector<Vec3>& way, const Outlook& who) const {
        float hidden = 0.0f, all = 0.0f;
        for (std::size_t k = 1; k < way.size(); ++k) {
            const float metres = flat_distance(way[k - 1], way[k]);
            for (float at = check_m; at <= metres; at += check_m) {
                const Vec3 p = way[k - 1] + (way[k] - way[k - 1]) * (at / metres);
                if (flat_distance(p, way.back()) > n_.near_m) continue;
                all += 1.0f;
                hidden += std::ranges::any_of(pic_.dangers, [&](const Picture::Danger& d) { return sees(d, p); }) ? 0.0f : 1.0f;
            }
        }
        return all > 0.0f ? 2.0f * who.grasp * n_.wire_cost / boldness(who) * hidden / all : 0.0f;
    }

    void choose_way() {
        locate();
        plan_.failed.resize(in_.squad.ways.size());
        plan_.way = best_way(me_);
        plan_.why = why([&](const Outlook& who) { return best_way(who); });
        plan_.wires_weighed = static_cast<std::uint32_t>(plan_.wires.size());
        if (plan_.way < 0) return;
        plan_.stops.clear();
        aim_for_way();
        plan_.leg = 0;
        plan_.moved_at = in_.clock.tick;
        send_part();
        Vec3 from = centre_of_goers();
        for (const Vec3 to : way()) {
            const int parts = std::max(1, static_cast<int>(std::ceil(flat_distance(from, to) / n_.bound_m)));
            for (int k = 1; k <= parts; ++k) plan_.stops.push_back(from + (to - from) * (static_cast<float>(k) / static_cast<float>(parts)));
            from = to;
        }
        enter(SquadPhase::Cover);
    }

    // Чем сильнее его оружие, тем нужнее он на месте, с огнём.
    float firepower(std::size_t i) const { return in_.squad.firepower.empty() ? 1.0f : in_.squad.firepower[i]; }

    // Идёт половина, сначала те, чей огонь слабее, из них те, кому ближе. Командир остаётся с теми, кто держит огнём: оттуда видно всех.
    void send_part() {
        std::vector<std::size_t> able;
        for (std::size_t i = 0; i < people_.size(); ++i) {
            if (people_[i] && i != my_index() && !pic_.men[i].low_ammo) able.push_back(i);
        }
        std::ranges::stable_sort(able, {}, [&](std::size_t i) { return std::pair(firepower(i), flat_distance(*people_[i], way().front())); });
        // Средний посылает половину. Смелый бросает в бой больше, осторожный оставляет больше на огне.
        const auto count = std::max<std::size_t>(least_going + 1, static_cast<std::size_t>(std::lround(static_cast<float>(people_.size()) / 2.0f * boldness(me_))));
        plan_.half.assign(people_.size(), 0);
        for (std::size_t k = 0; k < std::min(able.size(), count); ++k) plan_.half[able[k]] = 1;
    }

    Vec3 centre_of_goers() const {
        Vec3 sum;
        float count = 0.0f;
        for (std::size_t i = 0; i < people_.size(); ++i) {
            if (goes(i) && people_[i]) sum = sum + *people_[i], count += 1.0f;
        }
        return count > 0.0f ? sum * (1.0f / count) : plan_.start;
    }

    // Не вышло: назад, где не видно, и другим подходом. К тому, который не удался, не возвращается.
    void fail_way(bool mined) {
        plan_.failed[static_cast<std::size_t>(plan_.way)] = 1;
        plan_.mined = mined;
        plan_.way = -1;
        plan_.signal = Signal::None;
        plan_.lost_before = plan_.lost;
        plan_.half.clear();
        plan_.line.clear();
        plan_.wanted.clear();
        plan_.attack_since = -1;
        goal_ = in_.squad.task;
        enter(SquadPhase::Approach);
    }

    void note_wires() {
        plan_.wires.clear();
        std::ranges::copy_if(in_.knowledge.tripwires, std::back_inserter(plan_.wires), [&](const Tripwire& wire) { return wire.side != in_.self.side; });
    }

    // Нашли растяжку: стоит ли идти дальше, или другим подходом теперь выйдет дешевле.
    bool must_change_way() {
        if (plan_.wires.size() == plan_.wires_weighed || plan_.leg >= plan_.stops.size()) return false;
        plan_.wires_weighed = static_cast<std::uint32_t>(plan_.wires.size());
        const Vec3 here = centre_of_goers();
        const float rest = cost_of(here, {plan_.stops.begin() + plan_.leg, plan_.stops.end()});
        for (std::size_t k = 0; k < in_.squad.ways.size(); ++k) {
            if (!plan_.failed[k] && static_cast<std::int8_t>(k) != plan_.way && cost_of(here, in_.squad.ways[k]) < rest) return true;
        }
        return false;
    }

    // Свои уже в окопе: кто держал огнём, идёт к ним той же дорогой, если на ней не опаснее, чем там, где он лежит.
    void join_trench() {
        for (std::size_t i = 0; i < people_.size(); ++i) {
            if (!people_[i] || goes(i)) continue;
            if (!joins(i) && (pic_.men[i].low_ammo || !is_safer_to_join(*people_[i]))) continue;
            plan_.half[i] = flat_distance(*people_[i], goal_.place) < n_.lift_m ? going : joining;
            if (joins(i)) tell(i, {OrderKind::Take, next_on_way(*people_[i]), n_.landing_m, goal_.risk}, OrderReason::JoinTrench);
            else plan_.told[i] = {{OrderKind::Take, goal_.place, 2.0f * n_.landing_m, goal_.risk}, -1};
        }
    }

    bool is_safer_to_join(Vec3 from) const {
        float metres = 0.0f;
        Vec3 before = from;
        for (const Vec3 to : way()) metres += flat_distance(before, to), before = to;
        return cost_of(from, way()) / metres - n_.way_length_cost <= exposure(from);
    }

    // Следующий поворот той дороги, по которой прошли первые.
    Vec3 next_on_way(Vec3 from) const {
        std::size_t next = 0;
        float least_m = flat_distance(from, way().front());
        for (std::size_t k = 1; k < way().size(); ++k) {
            const float metres = distance_to_way(from, way()[k - 1], way()[k]);
            if (metres <= least_m) least_m = metres, next = flat_distance(from, way()[k]) < n_.lane_m && k + 1 < way().size() ? k + 1 : k;
        }
        return way()[next];
    }

    // Одни идут от места к месту, другие держат огнём всех, кто видит следующую перебежку.
    void storm() {
        const auto count = std::ranges::count_if(people_, [&](const auto& place) { return place && goes(static_cast<std::size_t>(&place - people_.data())); });
        if (count < least_going) return fail_way(false);
        if (must_change_way()) return fail_way(true);
        if (plan_.leg >= plan_.stops.size()) {
            if (!is_taken() && past_s(plan_.since) > n_.fire_s) return fail_way(false);
            if (is_taken() && is_quiet_at(goal_.place, 2.0f * n_.landing_m, n_.press_s)) {
                if (const auto next = next_trench()) plan_.stops.push_back(*next), plan_.moved_at = in_.clock.tick;
                else if (is_quiet_at(goal_.place, n_.lift_m, n_.settle_s)) return settle();
            }
        } else if (plan_.phase == SquadPhase::Cover) {
            if (past_s(plan_.moved_at) > n_.fire_s) return has_entered() ? settle() : fail_way(false);  // занятый кусок окопа не бросают
            if (way_is_clear()) start_leg();
        } else if (are_there()) {
            plan_.moved_at = in_.clock.tick;
            ++plan_.leg;
            enter(SquadPhase::Cover);
        } else if (past_s(plan_.since) > n_.leg_s) {
            enter(SquadPhase::Cover);  // залегли на полпути: ещё раз под огнём
        }
        if (has_entered()) join_trench();
        for (std::size_t i = 0; i < people_.size(); ++i) {
            if (!goes(i) || !people_[i]) continue;
            if (plan_.phase == SquadPhase::Bound) tell(i, plan_.told[i].order, idea());
            else if (is_hidden(*people_[i])) tell(i, {OrderKind::Hold, *people_[i], 2.0f * n_.landing_m, goal_.risk, goal_.place}, OrderReason::WatchThere);
            else tell(i, cover(target_of(i, foes())), OrderReason::PinEnemy);
        }
        fire_from(plan_.line);
    }

    // Замысел словами: с какой стороны от прямой дороги к назначенному месту врываются.
    OrderReason idea() const {
        if (plan_.idea == DefenceIdea::ThrowOut) return OrderReason::ThrowOut;
        if (plan_.leg + 1u >= plan_.stops.size()) return OrderReason::BreakIn;
        const Vec3 straight = in_.squad.task.place - *in_.squad.rally, ours = way().back() - *in_.squad.rally;
        const float aside = (straight.x * ours.y - straight.y * ours.x) / std::hypot(straight.x, straight.y) * (straight.y < 0.0f ? -1.0f : 1.0f);  // право и лево как на карте
        if (std::abs(aside) < n_.lift_m) return OrderReason::GoStraight;
        return aside > 0.0f ? OrderReason::FlankLeft : OrderReason::FlankRight;
    }

    bool has_entered() const {
        return plan_.leg > 0 && std::ranges::any_of(in_.squad.enemy_places, [&](Vec3 place) { return flat_distance(place, plan_.stops[plan_.leg - 1u]) < n_.landing_m; });
    }

    // Ворвались: дальше по окопу к назначенному месту, от излома к излому, пока он не кончится.
    std::optional<Vec3> next_trench() const {
        std::optional<Vec3> best;
        for (const Vec3 place : in_.squad.enemy_places) {
            const float metres = flat_distance(place, goal_.place);
            if (metres < n_.landing_m || metres > n_.lift_m || flat_distance(place, in_.squad.task.place) >= flat_distance(goal_.place, in_.squad.task.place)) continue;
            if (!best || metres < flat_distance(*best, goal_.place)) best = place;
        }
        return best;
    }

    static constexpr std::ptrdiff_t least_going = 2;

    // Кто видит следующую перебежку и не прижат. Их просит прижать и группу огня. Никто не видит: можно идти сразу.
    bool way_is_clear() {
        const float patience = 1.0f / boldness(me_);
        const Vec3 to = plan_.stops[plan_.leg];
        const Vec3 from = centre_of_goers();
        plan_.wanted.clear();
        bool clear = true;
        for (const Picture::Danger& d : pic_.dangers) {
            const bool on_way = sees(d, from + (to - from) * 0.33f) || sees(d, from + (to - from) * 0.67f) || sees(d, to);
            if (!on_way) continue;
            plan_.wanted.push_back(d.place);
            clear = clear && is_pinned(d, patience);
        }
        return clear;
    }

    void start_leg() {
        enter(SquadPhase::Bound);
        const bool last = plan_.leg + 1u == plan_.stops.size();
        if (last) plan_.signal = Signal::Rush;
        const Vec3 to = plan_.stops[plan_.leg];
        std::vector<Vec3> taken;
        for (std::size_t i = 0; i < people_.size(); ++i) {
            if (!goes(i) || !people_[i]) continue;
            plan_.told[i] = {{OrderKind::Take, spot_near(*people_[i], to, taken, last), n_.landing_m, goal_.risk, std::nullopt, plan_.wanted.empty() && !last}, -1};  // последняя на дно окопа, а не к брустверу
            taken.push_back(plan_.told[i].order.place);
        }
    }

    // Место у конца перебежки: где не видно, если такое рядом есть, и не вплотную к соседу.
    Vec3 spot_near(Vec3 from, Vec3 to, const std::vector<Vec3>& taken, bool into_trench) const {
        constexpr int reach = 3;
        constexpr float step_m = 2.0f;
        std::vector<std::pair<float, Vec3>> spots;
        for (int y = -reach; y <= reach; ++y) {
            for (int x = -reach; x <= reach; ++x) {
                Vec3 p = to + Vec3{static_cast<float>(x) * step_m, static_cast<float>(y) * step_m, 0.0f};
                if (!terrain_.contains(ground(p))) continue;
                p.z = terrain_.height_at(ground(p));
                if (std::ranges::any_of(taken, [&](Vec3 other) { return flat_distance(other, p) < 1.5f * n_.landing_m; })) continue;
                if (into_trench && p.z > terrain_.height_at(ground(to)) + trench_m) continue;
                const float cost = flat_distance(p, to) + (is_hidden(p, Stance::Crouching) ? 0.0f : n_.cover_search_m);
                spots.push_back({cost, p});
            }
        }
        // Внутрь дерева или камня не посылает.
        std::ranges::stable_sort(spots, {}, [](const auto& spot) { return spot.first; });
        const auto reachable = std::ranges::find_if(spots, [&](const auto& spot) { return navigation_.find_path({from, spot.second}).has_value(); });
        return reachable == spots.end() ? to : reachable->second;
    }

    // Дошли: больше половины идущих на своих местах, и никто не отстал надолго.
    bool are_there() const {
        int there = 0, all = 0;
        for (std::size_t i = 0; i < people_.size(); ++i) {
            if (!goes(i) || !people_[i]) continue;
            ++all;
            there += flat_distance(*people_[i], plan_.told[i].order.place) <= std::max(plan_.told[i].order.radius_m, 2.0f * n_.landing_m) ? 1 : 0;
        }
        return there == all || (past_s(plan_.since) > n_.bound_s * 2.0f && 2 * there > all);
    }

    // --- Где свои ---

    // Говорит всем: кто где лежит и стоит, кто куда сейчас пойдёт. Через эти дороги не стрелять.
    void say_where_own() {
        plan_.own_at.clear();
        for (std::size_t i = 0; i < people_.size(); ++i) {
            const FighterId who = in_.squad.members[i];
            if (pic_.men[i].fallen) plan_.own_at.push_back({who, *pic_.men[i].fallen, *pic_.men[i].fallen});
            if (!people_[i]) continue;
            const Order& order = plan_.told[i].order;
            const bool walks = order.kind == OrderKind::Take || order.kind == OrderKind::Withdraw || order.kind == OrderKind::Rescue;
            plan_.own_at.push_back({who, *people_[i], walks ? order.place : *people_[i], pic_.men[i].error_m});
        }
        plan_.keep_clear = plan_.own_at;
        for (const SquadPlan* friendly : in_.friends) plan_.keep_clear.insert(plan_.keep_clear.end(), friendly->own_at.begin(), friendly->own_at.end());
    }

    // Выстрел бойца i отсюда туда заденет своего: тот на линии, пойдёт через неё или он у самой цели.
    bool hits_own(std::size_t i, Vec3 from, Vec3 place) const {
        return std::ranges::any_of(plan_.keep_clear, [&](const OwnWay& own) {
            if (own.who == in_.squad.members[i]) return false;
            const Vec3 crossing = own.nearest_to_line(from, place);
            const float far = flat_distance(crossing, from);
            return flat_distance(own.nearest(place), place) < n_.landing_m * 2.0f + own.error_m ||
                   (far > n_.landing_m && far < flat_distance(place, from) + n_.lift_m && is_between(from, place, crossing, own.error_m));
        });
    }

    void attack(const Contact* enemy) {
        if (plan_.attack_since < 0 && plan_.phase != SquadPhase::Approach) {
            plan_.place = hidden_places();
            if (!plan_.place.empty()) enter(SquadPhase::Approach);
        }
        if (plan_.phase == SquadPhase::Approach) {
            const bool back = plan_.lost > 0 || !plan_.failed.empty();  // отходят под огнём: остановиться на открытом хуже
            if (!is_gathered() && (back || !bullets_near()) && past_s(plan_.since) < n_.approach_s) {
                if (!back) return gather_hidden();
                for (std::size_t i = 0; i < people_.size(); ++i) tell(i, {OrderKind::Withdraw, plan_.place[i], n_.landing_m, goal_.risk}, plan_.failed.empty() ? OrderReason::Leave : plan_.mined ? OrderReason::MinedWay : OrderReason::ChangeWay);
                return;
            }
            enter(SquadPhase::Advance);
        }
        if (plan_.attack_since < 0) plan_.attack_since = in_.clock.tick;
        if (is_held() && is_quiet_at(goal_.place, n_.lift_m, n_.settle_s)) return settle();
        // Собрались, где их не видно: сначала окоп обрабатывает группа огня. Нашли раньше: ждать нечего.
        if (!plan_.place.empty() && plan_.half.empty() && plan_.line.empty() && plan_.failed.empty() && !bullets_near() && past_s(plan_.attack_since) < n_.soften_s / boldness(me_)) return gather_hidden();
        // Потом вся атака бьёт с края скрытого места: подниматься, пока враг свободно стреляет, нельзя.
        if (!plan_.place.empty() && plan_.line.empty()) {
            plan_.line = firing_places();
            plan_.since = in_.clock.tick;
        }
        if (!in_.squad.ways.empty()) {
            if (plan_.line.empty()) plan_.line = where_all_are();
            if (plan_.way < 0) choose_way();
            return plan_.way < 0 ? fire_from(plan_.line) : storm();
        }
        if (!plan_.line.empty() && plan_.half.empty() && past_s(plan_.since) < n_.fire_s / boldness(me_)) return fire_from(plan_.line);
        fight(enemy);
    }

    // Говорит и пока ждёт: замолчавшего командира через silence_s сочтут пропавшим.
    void gather_hidden() {
        for (std::size_t i = 0; i < people_.size(); ++i) tell(i, {OrderKind::Take, plan_.place[i], n_.landing_m, goal_.risk, std::nullopt, true}, OrderReason::Approach);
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

    // Огонь переносят с окопа на окоп, а голову оттуда поднимут не сразу.
    void note_worked() {
        for (const Picture::Danger& d : pic_.dangers) {
            if (!is_under_fire(d)) continue;
            const auto found = std::ranges::find_if(plan_.worked, [&](Vec3 place) { return flat_distance(place, d.place) <= n_.aim_keep_m; });
            if (found != plan_.worked.end()) {
                plan_.worked_at[static_cast<std::size_t>(found - plan_.worked.begin())] = in_.clock.tick;
                continue;
            }
            plan_.worked.push_back(d.place);
            plan_.worked_at.push_back(in_.clock.tick);
        }
    }

    bool was_worked(Vec3 place) const {
        for (std::size_t k = 0; k < plan_.worked.size(); ++k) {
            if (flat_distance(plan_.worked[k], place) <= n_.aim_keep_m && past_s(plan_.worked_at[k]) < n_.calm_s) return true;
        }
        return false;
    }

    // Просили прижать место, а туда давно никто не бил: огонь пора перенести.
    bool must_shift(const ToldOrder& told) const {
        if (told.since < 0 || past_s(told.since) < n_.repeat_s) return false;
        const auto waits = [&](const SquadPlan& plan) { return std::ranges::any_of(plan.wanted, [&](Vec3 place) { return !was_worked(place); }); };
        return waits(plan_) || std::ranges::any_of(in_.friends, [&](const SquadPlan* friendly) { return waits(*friendly); });
    }

    // Бьёт ли туда кто-нибудь из своих на самом деле, а не только по приказу.
    bool is_under_fire(const Picture::Danger& d) const {
        for (std::size_t i = 0; i < people_.size(); ++i) {
            const Order& order = plan_.told[i].order;
            if (people_[i] && order.kind == OrderKind::Cover && flat_distance(order.place, d.place) <= n_.aim_keep_m && pic_.men[i].quiet_s < n_.press_s) return true;
        }
        for (const SquadPlan* friendly : in_.friends) {
            for (std::size_t i = 0; i < std::min(friendly->told.size(), friendly->tried.size()); ++i) {
                const ToldOrder& told = friendly->told[i];
                if (told.order.kind == OrderKind::Cover && told.at >= 0 && friendly->tried[i] == 0 && flat_distance(told.order.place, d.place) <= n_.aim_keep_m) return true;
            }
        }
        return in_.friends.empty() && in_.squad.helpers_at && in_.signal != Signal::Leave && reaches(*in_.squad.helpers_at, d.place);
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
        const std::vector<Vec3> all = where_all_are(), promised = asked_places(i);
        std::optional<Vec3> best;
        float least_m = 0.0f;
        for (int y = -reach; y <= reach; ++y) {
            for (int x = -reach; x <= reach; ++x) {
                Vec3 p = *people_[i] + Vec3{static_cast<float>(x) * step_m, static_cast<float>(y) * step_m, 0.0f};
                const float metres = flat_distance(p, *people_[i]);
                if (metres <= 2.0f * n_.landing_m || (best && metres >= least_m) || !terrain_.contains(ground(p))) continue;
                p.z = terrain_.height_at(ground(p));
                const auto crowded = [&](std::size_t other) { return other != i && people_[other] && flat_distance(all[other], p) < n_.landing_m * 2.0f; };
                bool free = std::ranges::none_of(promised, [&](Vec3 place) { return flat_distance(place, p) < n_.landing_m * 2.0f; });
                for (std::size_t other = 0; other < all.size() && free; ++other) free = !crowded(other);
                if (!free || !is_hidden(p, hidden)) continue;
                const bool fires = std::ranges::any_of(targets, [&](Vec3 t) { return !is_on_line(i, p, t, all) && !spoils_attack(i, p, t) && reaches(p, t); });
                if (fires) best = p, least_m = metres;
            }
        }
        return best;
    }

    void fire_from(std::vector<Vec3>& places) {
        std::vector<Vec3> targets = foes();
        // Свои врываются в окоп: бьёт только в стороне от них.
        const auto is_near_own = [&](Vec3 place) {
            if (in_.signal != Signal::Rush && plan_.signal != Signal::Rush) return false;
            if (plan_.keep_clear.empty()) return flat_distance(place, goal_.place) < n_.lift_m;
            return std::ranges::any_of(plan_.keep_clear, [&](const OwnWay& own) { return flat_distance(own.nearest(place), place) < n_.lift_m; });
        };
        std::erase_if(targets, is_near_own);
        for (std::size_t i = 0; i < people_.size(); ++i) {
            if (goes(i) || joins(i)) continue;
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
            const bool moving = people_[i] && flat_distance(*people_[i], places[i]) > n_.landing_m * ((told.order.kind == OrderKind::Cover || told.order.kind == OrderKind::Hold) && !moved ? 3.0f : 1.0f) && past_s(plan_.since) < n_.approach_s;
            if (moving) {
                tell(i, {OrderKind::Take, places[i], n_.landing_m, goal_.risk}, told.order.kind == OrderKind::Cover ? OrderReason::NewPlace : OrderReason::Approach);
                continue;
            }
            const Vec3 place = is_near_own(told.order.place) ? free_target(i, targets) : target_of(i, targets);
            if (is_near_own(place) || (people_[i] && hits_own(i, *people_[i], place))) tell(i, {OrderKind::Hold, places[i], n_.landing_m, goal_.risk, place}, OrderReason::WatchThere);
            else tell(i, cover(place), is_wanted(place) ? OrderReason::HoldForFlank : OrderReason::PinEnemy);
        }
    }

    // Куда начал бить, туда и бьёт, пока там есть кого прижимать.
    Vec3 target_of(std::size_t i, const std::vector<Vec3>& targets) const {
        const ToldOrder& told = plan_.told[i];
        const bool keep = told.at >= 0 && told.order.kind == OrderKind::Cover && (targets.empty() || is_enemy_place(told.order.place)) &&
                          people_[i] && !spoils_attack(i, *people_[i], told.order.place) && !must_shift(told);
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
            const bool asked = is_wanted(place);
            return 2 * busy + (asked ? 0 : 6) + (was_worked(place) ? 3 : 0) + (failed ? 50 : 0) + (free ? 0 : 100) + (spoils_attack(i, *people_[i], place) ? 1000 : 0);
        };
        return *std::ranges::min_element(foes, {}, cost);
    }

    // Мешает идти, и своей атаке, и той, которую прикрывают.
    bool is_wanted(Vec3 place) const {
        const auto asks = [&](const SquadPlan& plan) { return std::ranges::any_of(plan.wanted, [&](Vec3 wanted) { return flat_distance(wanted, place) <= n_.aim_keep_m; }); };
        return asks(plan_) || std::ranges::any_of(in_.friends, [&](const SquadPlan* friendly) { return asks(*friendly); });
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
    bool spoils_attack(std::size_t i, Vec3 from, Vec3 place) const { return in_.friends.empty() ? past_s(0) > n_.soften_s && crosses_own(from, place) : hits_own(i, from, place); }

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
    bool is_between(Vec3 from, Vec3 place, Vec3 person, float error_m = 0.0f) const {
        const Vec3 way = place - from, to = person - from;
        const float far = std::hypot(way.x, way.y), ahead = far > 0.0f ? (to.x * way.x + to.y * way.y) / far : 0.0f;
        // Вровень с ним, в том же окопе, не мешает. Чем дальше вперёд, тем шире надо брать.
        return ahead > 0.0f && std::abs(to.x * way.y - to.y * way.x) / far < std::min(ahead, n_.landing_m + error_m);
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
        if (!in_.squad.trench.empty()) {
            if (plan_.home.empty()) plan_.home = plan_.place;
            find_breach();
            if (plan_.breach || count_near_trench() > 0) plan_.pressed_at = in_.clock.tick;
            else if (plan_.pressed_at >= 0 && past_s(plan_.pressed_at) > n_.lively_s) plan_.pressed_at = -1;
            const DefenceIdea idea = choose_idea(me_);
            if (idea != plan_.idea) plan_.why = why([&](const Outlook& who) { return choose_idea(who); });
            carry_out(idea);
        }
        guard(1000.0f, OrderReason::Sector);
    }

    // --- Замысел обороны: держать места, встретить у входа, перекрыть окоп или выбить ---

    TrenchLine trench() const { return TrenchLine(in_.squad.trench); }

    // Где враг в нашем окопе и сколько их. Помнит, пока там недавно кого-то замечали.
    void find_breach() {
        std::optional<Vec3> place;
        std::uint8_t count = 0;
        for (const Contact& c : in_.knowledge.contacts) {
            const bool fresh = pic_.unseen_s(c) < n_.settle_s && c.position_error_m <= n_.aim_error_m;
            if (!is_known_foe(c) || !fresh || trench().nearest(c.last_position).off_m > std::max(n_.landing_m, c.position_error_m)) continue;
            const auto apart = [&](Vec3 p) { return plan_.breach ? flat_distance(p, *plan_.breach) : 0.0f; };
            if (!place || apart(c.last_position) < apart(*place)) place = c.last_position;
            ++count;
        }
        if (place) {
            if (!plan_.breach) plan_.attack_since = in_.clock.tick;
            plan_.breach_count = plan_.breach ? std::max(count, plan_.breach_count) : count;
            plan_.breach = place;
            plan_.breach_at = in_.clock.tick;
            return;
        }
        if (!plan_.breach) return;
        const bool seen_empty = std::ranges::any_of(people_, [&](const auto& person) { return person && flat_distance(*person, *plan_.breach) <= 2.0f * n_.landing_m; });
        if (past_s(plan_.breach_at) > (seen_empty ? n_.settle_s : n_.lively_s)) plan_.breach.reset(), plan_.attack_since = -1;
    }

    // Сколько признаков, что к окопу идут этим подходом: кого видели или слышали в последних его метрах.
    std::size_t signs_at(std::size_t entry) const {
        return static_cast<std::size_t>(std::ranges::count_if(in_.knowledge.contacts, [&](const Contact& c) {
            if (!is_known_foe(c) && !is_noise(c)) return false;
            if (pic_.unseen_s(c) > n_.calm_s || c.position_error_m > n_.lift_m || flat_distance(c.last_position, in_.squad.ways[entry].back()) > n_.near_m) return false;
            return entry_near(c.last_position) == entry;
        }));
    }

    // Кто-то шумит, а из своих там никого.
    bool is_noise(const Contact& c) const {
        if (c.subject || c.side || c.confidence < n_.enemy_confidence) return false;
        return std::ranges::none_of(people_, [&](const auto& person) { return person && flat_distance(*person, c.last_position) <= n_.cover_radius_m + c.position_error_m; });
    }

    std::size_t entry_near(Vec3 place) const {
        const auto metres = [&](const std::vector<Vec3>& way) {
            float least = 1e9f;
            for (std::size_t k = 1; k < way.size(); ++k) least = std::min(least, distance_to_way(place, way[k - 1], way[k]));
            return least;
        };
        return static_cast<std::size_t>(std::ranges::min_element(in_.squad.ways, {}, metres) - in_.squad.ways.begin());
    }

    // Сколько метров окопа между ним и этим местом.
    float along_to(Vec3 person, Vec3 place) const { return trench().nearest(person).along_m - trench().nearest(place).along_m; }

    std::size_t count_near(Vec3 place, float metres) const {
        return static_cast<std::size_t>(std::ranges::count_if(people_, [&](const auto& person) { return person && std::abs(along_to(*person, place)) <= metres; }));
    }

    std::size_t count_able() const {
        return static_cast<std::size_t>(std::ranges::count_if(people_, [](const auto& person) { return person.has_value(); }));
    }

    std::size_t enough_to_throw() const { return enough_to_throw(me_); }
    std::size_t enough_to_throw(const Outlook& who) const { return static_cast<std::size_t>(std::ceil(n_.throw_share / boldness(who) * static_cast<float>(plan_.breach_count))); }

    // Удержать нельзя: ворвавшихся не меньше, чем своих, или потери велики, а выбить некем, или не выбили за regain_s.
    bool cannot_hold(const Outlook& who) const {
        const std::size_t able = count_able();
        const bool many_lost = static_cast<float>(count_lost()) >= bearable_losses(who) * static_cast<float>(people_.size());
        if (plan_.breach) return able <= plan_.breach_count || past_s(plan_.attack_since) > n_.regain_s || (many_lost && able < enough_to_throw(who));
        return many_lost && able <= count_near_trench();
    }

    // Сколько врагов недавно замечали у нашего окопа.
    std::size_t count_near_trench() const {
        return static_cast<std::size_t>(std::ranges::count_if(pic_.dangers, [&](const Picture::Danger& d) { return d.known && d.alive_s < n_.calm_s && trench().nearest(d.place).off_m < n_.near_m; }));
    }

    // Не додумался до замысла: держит места. Перекрыть окоп догадается почти любой, встретить у входа и выбить уже не каждый.
    DefenceIdea choose_idea(const Outlook& who) {
        const std::size_t known = ideas_of(who, 4);
        if (plan_.breach) {
            if (known < 2) return DefenceIdea::HoldPlaces;
            if (plan_.idea == DefenceIdea::ThrowOut) return past_s(plan_.idea_since) > n_.fire_s ? DefenceIdea::Seal : DefenceIdea::ThrowOut;
            const bool ready = known >= 4 && plan_.idea == DefenceIdea::Seal && past_s(plan_.idea_since) > n_.repeat_s && count_near(*plan_.breach, 2.0f * n_.lift_m) >= enough_to_throw(who);
            return ready ? DefenceIdea::ThrowOut : DefenceIdea::Seal;
        }
        if (known < 3) return DefenceIdea::HoldPlaces;
        std::size_t most = 0;
        for (std::size_t entry = 0; entry < in_.squad.ways.size(); ++entry) {
            const std::size_t signs = signs_at(entry);
            const bool meets = plan_.idea == DefenceIdea::Meet && plan_.entry == entry;
            if (signs <= most || (!meets && count_near(in_.squad.ways[entry].back(), n_.lift_m) > std::min(signs, most_at_entry))) continue;
            most = signs;
            plan_.entry = static_cast<std::uint8_t>(entry);
        }
        return most > 0 ? DefenceIdea::Meet : DefenceIdea::HoldPlaces;
    }

    static constexpr std::size_t most_at_entry = 2;  // у входа не больше троих: остальные смотрят за другими подходами

    void carry_out(DefenceIdea idea) {
        if (idea != plan_.idea) {
            plan_.idea = idea;
            plan_.idea_since = in_.clock.tick;
            plan_.half.clear();
            plan_.signal = Signal::None;
            if (idea == DefenceIdea::HoldPlaces) plan_.place = plan_.home;
            if (idea == DefenceIdea::ThrowOut) send_to_throw_out();
        }
        switch (idea) {
            case DefenceIdea::HoldPlaces: return;
            case DefenceIdea::Meet: {
                const Vec3 entry = in_.squad.ways[plan_.entry].back();
                gather(entry, n_.landing_m, std::min(signs_at(plan_.entry), most_at_entry) + 1);
                for (std::size_t i = 0; i < people_.size(); ++i) {
                    if (is_gathered_at(i, entry) && !plan_.sector.empty()) plan_.sector[i] = plan_.entry;
                }
                return;
            }
            case DefenceIdea::Seal:
                pull_lone();
                return gather(*plan_.breach, 2.0f * n_.lane_m, std::min(enough_to_throw(), count_able() > most_at_entry ? count_able() - most_at_entry : 1));
            case DefenceIdea::ThrowOut: return throw_out();
        }
    }

    bool is_gathered_at(std::size_t i, Vec3 place) const { return people_[i] && std::abs(along_to(plan_.place[i], place)) <= 2.0f * n_.lift_m; }

    // По одному за раз зовёт того, кому сюда ближе и безопаснее, пока у этого места не соберётся сколько нужно.
    void gather(Vec3 place, float away_m, std::size_t need) {
        std::optional<std::size_t> nearest;
        float least = 0.0f;
        std::size_t here = 0;
        for (std::size_t i = 0; i < people_.size(); ++i) {
            if (!people_[i]) continue;
            if (is_gathered_at(i, place)) { ++here; continue; }
            if (pic_.men[i].low_ammo || is_asked(i) || (plan_.patient && plan_.helper == in_.squad.members[i])) continue;
            const float cost = cost_of(*people_[i], {place});
            if (!nearest || cost < least) least = cost, nearest = i;
        }
        if (here >= need || !nearest) return;
        if (const auto post = post_near(place, away_m, along_to(*people_[*nearest], place) < 0.0f ? -1.0f : 1.0f)) plan_.place[*nearest] = *post;
    }

    // Свободное место в окопе с этой стороны, не ближе away_m.
    std::optional<Vec3> post_near(Vec3 place, float away_m, float side) const {
        const TrenchLine line = trench();
        for (float metres = away_m; metres <= 2.0f * n_.lift_m; metres += n_.landing_m) {
            const float along = line.nearest(place).along_m + side * metres;
            if (along < 0.0f || along > line.length_m()) return std::nullopt;
            const Vec3 post = line.at(along);
            if (std::ranges::none_of(plan_.place, [&](Vec3 other) { return flat_distance(other, post) < 1.5f * n_.landing_m; })) return post;
        }
        return std::nullopt;
    }

    // Кто остался с одной стороны прорыва один, того зовёт к своим, если есть дорога мимо врага.
    void pull_lone() {
        std::optional<std::size_t> left, right;
        std::size_t on_left = 0, on_right = 0;
        for (std::size_t i = 0; i < people_.size(); ++i) {
            if (!people_[i]) continue;
            if (along_to(*people_[i], *plan_.breach) < 0.0f) ++on_left, left = i;
            else ++on_right, right = i;
        }
        const auto lone = on_left == 1 && on_right > 1 ? left : on_right == 1 && on_left > 1 ? right : std::nullopt;
        if (!lone || is_asked(*lone) || along_to(plan_.place[*lone], *plan_.breach) * along_to(*people_[*lone], *plan_.breach) < 0.0f) return;
        const auto post = post_near(*plan_.breach, 2.0f * n_.lane_m, lone == left ? 1.0f : -1.0f);
        if (!post) return;
        const auto path = navigation_.find_path({*people_[*lone], *post});
        if (path && std::ranges::none_of(*path, [&](Vec3 p) { return flat_distance(p, *plan_.breach) < n_.lane_m; })) plan_.place[*lone] = *post;
    }

    // Идут ближайшие с той стороны, где своих больше, на одного больше, чем врагов. Остальные держат огнём.
    void send_to_throw_out() {
        std::vector<std::size_t> row;
        const auto right = std::ranges::count_if(people_, [&](const auto& person) { return person && along_to(*person, *plan_.breach) >= 0.0f; });
        const float side = 2 * right >= static_cast<std::ptrdiff_t>(count_able()) ? 1.0f : -1.0f;
        for (std::size_t i = 0; i < people_.size(); ++i) {
            if (people_[i] && i != my_index() && !is_asked(i) && !pic_.men[i].low_ammo && side * along_to(*people_[i], *plan_.breach) >= 0.0f) row.push_back(i);
        }
        std::ranges::stable_sort(row, {}, [&](std::size_t i) { return std::pair(firepower(i), std::abs(along_to(*people_[i], *plan_.breach))); });
        row.resize(std::min<std::size_t>(row.size(), plan_.breach_count + 1u));
        plan_.half.assign(people_.size(), 0);
        plan_.stops.clear();
        plan_.leg = 0;
        for (const std::size_t i : row) plan_.half[i] = going;
        if (row.empty()) return;
        const float from = trench().nearest(*plan_.breach).along_m;
        for (float metres = std::abs(along_to(*people_[row.front()], *plan_.breach)) - n_.lane_m; metres > n_.landing_m; metres -= n_.lane_m) plan_.stops.push_back(trench().at(from + side * metres));
        plan_.stops.push_back(*plan_.breach);
        enter(SquadPhase::Cover);
    }

    // От излома к излому, пока там прижаты огнём. Дошли: окоп снова свой, или там снова кого-то заметили.
    void throw_out() {
        if (plan_.phase == SquadPhase::Cover && plan_.leg < plan_.stops.size() && way_is_clear()) start_leg();
        else if (plan_.phase == SquadPhase::Bound && are_there()) ++plan_.leg, enter(SquadPhase::Cover);
        else if (plan_.phase == SquadPhase::Bound && past_s(plan_.since) > n_.leg_s) enter(SquadPhase::Cover);
        for (std::size_t i = 0; i < people_.size(); ++i) {
            if (!goes(i) || !people_[i]) continue;
            if (plan_.phase == SquadPhase::Bound) tell(i, plan_.told[i].order, OrderReason::ThrowOut);
            else if (reaches(*people_[i], *plan_.breach)) tell(i, cover(*plan_.breach), OrderReason::ThrowOut);
            else tell(i, {OrderKind::Hold, *people_[i], 2.0f * n_.landing_m, goal_.risk, *plan_.breach}, OrderReason::ThrowOut);
            plan_.place[i] = *people_[i];
        }
    }

    // Зачем он стоит здесь, а не на своём обычном месте.
    OrderReason reason_at(std::size_t i, OrderReason calm) const {
        if (plan_.idea == DefenceIdea::HoldPlaces || goal_.kind != OrderKind::Hold) return calm;
        const Vec3 focus = plan_.breach ? *plan_.breach : in_.squad.ways[plan_.entry].back();
        if (!is_gathered_at(i, focus)) return calm;
        if (!plan_.breach) return OrderReason::MeetThem;
        return along_to(plan_.place[i], focus) * along_to(*people_[i], focus) < 0.0f ? OrderReason::GatherOwn : OrderReason::SealTrench;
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
            if (!people_[i] || goes(i) || is_asked(i) || (plan_.patient && plan_.helper == in_.squad.members[i])) continue;
            const bool fires = threat && !pic_.men[i].low_ammo && flat_distance(*people_[i], plan_.place[i]) <= post_m() && (plan_.breach || !is_last_watcher(i, *threat));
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
            else tell(i, {OrderKind::Hold, plan_.place[i], reason_at(i, calm) == calm ? post_m() : 1.5f * n_.landing_m, goal_.risk, watch_of(i)}, pic_.men[i].low_ammo ? OrderReason::SaveAmmo : reason_at(i, calm));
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
        if (plan_.breach && goal_.kind == OrderKind::Hold && is_gathered_at(i, *plan_.breach)) return plan_.breach;
        if (plan_.sector.empty()) return std::nullopt;
        const Picture::Danger* best = nullptr;
        for (const Picture::Danger& d : pic_.dangers) {
            if (d.known && d.alive_s < n_.lively_s && sector_of(d.place) == plan_.sector[i] && (!best || d.alive_s < best->alive_s)) best = &d;
        }
        const std::optional<Vec3>& told = plan_.told[i].order.watch;
        if (best && told && flat_distance(*told, best->place) <= 2.0f * n_.aim_keep_m) return told;
        return best ? best->place : watch_point(i).value_or(approaches()[plan_.sector[i]]);
    }

    // Самое дальнее место подхода, которое с его поста видно: за деревьями смотреть не на что.
    std::optional<Vec3> watch_point(std::size_t i) const {
        if (goal_.kind != OrderKind::Hold || plan_.sector[i] >= in_.squad.ways.size()) return std::nullopt;
        const std::vector<Vec3>& way = in_.squad.ways[plan_.sector[i]];
        const Vec3 up{0.0f, 0.0f, body_.at(Stance::Standing, true).eye_m};
        for (std::size_t k = 1; k < way.size(); ++k) {
            const float metres = flat_distance(way[k - 1], way[k]);
            for (float at = 0.0f; at < metres; at += check_m) {
                Vec3 p = way[k - 1] + (way[k] - way[k - 1]) * (at / metres);
                p.z = terrain_.height_at(ground(p));
                if (flat_distance(p, plan_.place[i]) <= n_.sight_m && terrain_.visibility({plan_.place[i] + up, p + up}).visible) return p;
            }
        }
        return way.back();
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
        if (plan_.breach && goal_.kind == OrderKind::Hold) return plan_.breach;  // враг в окопе важнее всех остальных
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
                if (people_[i] && !is_asked(i) && (!nearest || flat_distance(plan_.place[i], plan_.place[*empty]) < flat_distance(plan_.place[*nearest], plan_.place[*empty]))) nearest = i;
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
            if (!lies || std::ranges::find(plan_.helped, in_.squad.members[i]) != plan_.helped.end() || is_sent_to(*lies) || !is_safe(*lies)) continue;
            const auto helper = helper_for(*lies, [&](std::size_t other) { return !is_asked(other); });
            if (!helper || !is_safe_way(*people_[*helper], *lies)) continue;
            plan_.patient = in_.squad.members[i];
            plan_.helper = in_.squad.members[*helper];
            plan_.help_since = in_.clock.tick;
            return send_help(*helper, *lies);
        }
    }

    void send_help(std::size_t helper, Vec3 place) { tell(helper, {OrderKind::Rescue, place, 0.75f * n_.landing_m, goal_.risk}, OrderReason::Aid); }

    // Лежащего там не видно ни с одного места, где враг может быть. Окоп, который так и не взяли, опасен, даже если молчит. Заботливый командир ждёт тишины меньше.
    bool is_safe(Vec3 place) const {
        if (plan_.breach && flat_distance(place, *plan_.breach) < n_.lift_m) return false;
        const float wait_s = n_.settle_s * factor(in_.character.care, 1.0f / n_.trait_spread);
        const Vec3 top = place + Vec3{0.0f, 0.0f, body_.at(Stance::Crouching, false).top_m};
        return std::ranges::none_of(pic_.dangers, [&](const Picture::Danger& d) {
            const bool quiet = is_ours(d) && d.alive_s >= wait_s;
            return !quiet && terrain_.visibility({d.place + Vec3{0.0f, 0.0f, body_.at(Stance::Standing, true).eye_m}, top}).visible;
        });
    }

    // Свой ли это окоп. Нападавшему только тот кусок, где его люди: остальной может молчать, пока к нему не подойдут.
    bool is_ours(const Picture::Danger& d) const {
        if (plan_.signal == Signal::Leave) return false;
        if (in_.squad.task.kind != OrderKind::Take || d.known) return is_taken() || goal_.kind == OrderKind::Hold;
        return std::ranges::any_of(people_, [&](const auto& person) { return person && flat_distance(*person, d.place) < n_.lift_m; });
    }

    bool is_safe_way(Vec3 from, Vec3 to) const {
        const float metres = flat_distance(from, to);
        for (float at = check_m; at < metres; at += check_m) {
            Vec3 p = from + (to - from) * (at / metres);
            p.z = terrain_.height_at(ground(p));
            if (!is_safe(p)) return false;
        }
        return true;
    }

    // Медик, если он близко, иначе ближайший, а от пулемёта отрывает последним. Командир сам не идёт, и последнего не посылает.
    std::optional<std::size_t> helper_for(Vec3 place, const auto& may_go) const {
        std::optional<std::size_t> best;
        float least_m = 2.0f * n_.near_m;
        const float least_power = in_.squad.firepower.empty() ? 1.0f : std::ranges::min(in_.squad.firepower);
        for (std::size_t i = 0; i < people_.size(); ++i) {
            if (!people_[i] || !may_go(i) || in_.squad.members[i] == in_.self.id) continue;
            const float metres = flat_distance(*people_[i], place) * (in_.squad.medic == in_.squad.members[i] ? 0.5f : 1.0f) * firepower(i) / least_power;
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
            if (past_s(plan_.since) < n_.assess_s * factor(me_.grasp, 1.0f / n_.trait_spread)) return;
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
        const float patience = 1.0f / boldness(me_);
        if (past_s(plan_.since) < n_.pin_s * patience) return false;
        if (plan_.leaving) return true;
        return !bullets_near() && (!in_.squad.rally || std::ranges::none_of(pic_.dangers, [&](const Picture::Danger& d) { return !is_pinned(d, patience) && sees_way(d); }));
    }

    // Знакомый давно молчит: выбит или ушёл. Про показанный окоп, который молчит с начала, ничего не известно: его тоже держать под огнём. Недавно шевелился: должен молчать под нашим огнём не меньше, чем длится рывок.
    bool is_pinned(const Picture::Danger& d, float patience) const {
        return (d.known && d.alive_s > n_.lively_s) || (d.alive_s > n_.bound_s * patience && was_worked(d.place));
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
            if (plan_.half[i] != plan_.moving || is_asked(i)) continue;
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
            case OrderReason::HoldForFlank:
            case OrderReason::CoverBound:
            case OrderReason::MainThreat:
            case OrderReason::Sector:
            case OrderReason::Settle:
            case OrderReason::SaveAmmo: return plan_.leaving;
            default: return true;
        }
    }

    static bool says_idea(OrderReason reason) {
        switch (reason) {
            case OrderReason::GoStraight:
            case OrderReason::FlankLeft:
            case OrderReason::FlankRight:
            case OrderReason::BreakIn:
            case OrderReason::MeetThem:
            case OrderReason::SealTrench:
            case OrderReason::ThrowOut: return true;
            default: return false;
        }
    }

    // Кем распорядился игрок, тому своего не говорит.
    void tell(std::size_t i, const Order& order, OrderReason reason) {
        if (!is_asked(i)) say(i, order, reason);
    }

    // Говорит, только если приказ изменился или прошлый пора повторить.
    void say(std::size_t i, const Order& order, OrderReason reason) {
        ToldOrder& told = plan_.told[i];
        if (!people_[i]) return;
        const bool leaves = plan_.leaving && reason != OrderReason::Player;
        const bool same = told.order.kind == order.kind && told.order.place == order.place && told.order.watch == order.watch && told.order.risk == order.risk;
        if (told.at >= 0 && same && past_s(told.at) < n_.repeat_s) return;
        if (!same && is_settling(told) && !is_urgent(reason)) return;
        told = {order, in_.clock.tick, same && told.since >= 0 ? told.since : in_.clock.tick};
        orders_.push_back({in_.squad.members[i], order, in_.self.pose.position, in_.squad.radio ? radio_m : n_.voice_m, leaves ? OrderReason::Leave : reason, says_idea(reason) || leaves ? plan_.why : Why{},
                           2.0f * in_.character.composure * (1.0f - in_.state.fear) - 1.0f});
    }

    const SquadNumbers& n_;
    const Terrain& terrain_;
    const Navigation& navigation_;
    const BodyShapes& body_;
    const CommandInput& in_;
    Order goal_;
    SquadPlan plan_;
    Picture pic_;
    Outlook me_;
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
