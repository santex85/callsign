#include "callsign/decision/decision.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <numeric>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "callsign/contracts/formulas.hpp"

namespace callsign {
namespace {

// Черта от -1 до 1, ноль это «средне».

float flat_distance(Vec3 a, Vec3 b) { return std::hypot(a.x - b.x, a.y - b.y); }

// Шанс, что случится за seconds, если каждую секунду он rate.
float chance_within(float rate, float seconds) { return 1.0f - std::exp(-rate * seconds); }

struct Numbers {
    float trait_spread, hit_rate, close_rate, close_s, threat_crowd;
    float exposure_crouching, exposure_prone, exposure_raised, exposure_covered, comfort, danger_from;
    float horizon_s, run_mps, crawl_slow, crawl_max_m, rise_s, dash_s;
    float pinned, pinned_free, pinned_from, tired_run;
    float foe_worth, kill_far, kill_near, sure_hit_m, guess_share, guess_s, seen_s, shaken_aim;
    float friend_worth, line_friend_m, line_beyond_m, friend_error_m, friend_known_from, friends_stay;
    float unknown_own, unknown_near, unknown_near_m, unknown_fired, fired_at_me_s, empty_m;
    float watch_worth, watch_seen, watch_duty, patience_s, look_s, spot_share, look_ahead_m, look_turn_m;
    float search_s, search_step, search_look_s;
    float shoot_s, same_target_m, rush_m;
    float cover_burst, cover_calm_s, cover_near_m, pause_s, cover_quiet_share;
    float reload_empty, reload_low, reload_low_share, thrift_magazines;
    float blind_m, grenade_kill, grenade_visible_share, grenade_error_m, grenade_friend_m, grenade_margin_s, grenade_s;
    float bleed_worth, bleed_patience, bandage_s, aid_care;
    float fire_position, path_cost, taken_m, same_place_m;
    float order_worth, order_trust, task_m, risk_spare, risk_any_cost;
    float retreat_gain_m, retreat_max_m, retreat_far_m, retreat_shame, rival_share;
    float still_s, lane_from, lane_m, resolve, stuck_s, fresh_s, pinned_shot, failed, impulse, freeze;
    std::size_t rejected_max;

    explicit Numbers(const ParameterTable& table) {
        const auto read = [&](const char* name, float& into, float min, float max) {
            into = static_cast<float>(table.at(name).value);
            if (!(into >= min && into <= max)) throw std::invalid_argument(std::string("решение: не подходит ") + name);
        };
        const auto part = [&](const char* name, float& into) { read(name, into, 0.0f, 1.0f); };
        const auto size = [&](const char* name, float& into) { read(name, into, 0.001f, 1000.0f); };
        const auto spread = [&](const char* name, float& into) { read(name, into, 1.0f, 10.0f); };
        spread("trait_spread", trait_spread);
        const auto worth = [&](const char* name, float& into) { read(name, into, 0.0f, 10.0f); };

        part("hit_rate", hit_rate);
        part("close_rate", close_rate);
        size("close_s", close_s);
        part("threat_crowd", threat_crowd);
        part("exposure_crouching", exposure_crouching);
        part("exposure_prone", exposure_prone);
        part("exposure_raised", exposure_raised);
        part("exposure_covered", exposure_covered);
        part("comfort", comfort);
        part("danger_from", danger_from);
        size("horizon_s", horizon_s);
        size("run_mps", run_mps);
        spread("crawl_slow", crawl_slow);
        size("crawl_max_m", crawl_max_m);
        size("rise_s", rise_s);
        size("dash_s", dash_s);
        worth("pinned", pinned);
        part("pinned_free", pinned_free);
        part("pinned_from", pinned_from);
        part("tired_run", tired_run);
        worth("foe_worth", foe_worth);
        part("kill_far", kill_far);
        part("kill_near", kill_near);
        size("sure_hit_m", sure_hit_m);
        part("guess_share", guess_share);
        size("guess_s", guess_s);
        size("seen_s", seen_s);
        part("shaken_aim", shaken_aim);
        worth("friend_worth", friend_worth);
        size("line_friend_m", line_friend_m);
        size("line_beyond_m", line_beyond_m);
        size("friend_error_m", friend_error_m);
        part("friend_known_from", friend_known_from);
        part("friends_stay", friends_stay);
        part("unknown_own", unknown_own);
        part("unknown_near", unknown_near);
        size("unknown_near_m", unknown_near_m);
        part("unknown_fired", unknown_fired);
        size("fired_at_me_s", fired_at_me_s);
        size("empty_m", empty_m);
        part("watch_worth", watch_worth);
        part("watch_seen", watch_seen);
        spread("watch_duty", watch_duty);
        size("patience_s", patience_s);
        size("look_s", look_s);
        part("spot_share", spot_share);
        size("look_ahead_m", look_ahead_m);
        size("look_turn_m", look_turn_m);
        size("search_s", search_s);
        size("search_step_deg", search_step);
        search_step *= 3.14159265f / 180.0f;
        size("search_look_s", search_look_s);
        size("shoot_s", shoot_s);
        size("same_target_m", same_target_m);
        size("rush_m", rush_m);
        read("cover_burst", cover_burst, 1.0f, 50.0f);
        size("cover_calm_s", cover_calm_s);
        size("cover_near_m", cover_near_m);
        size("pause_s", pause_s);
        part("cover_quiet_share", cover_quiet_share);
        worth("reload_empty", reload_empty);
        worth("reload_low", reload_low);
        part("reload_low_share", reload_low_share);
        size("thrift_magazines", thrift_magazines);
        size("blind_m", blind_m);
        part("grenade_kill", grenade_kill);
        part("grenade_visible_share", grenade_visible_share);
        size("grenade_error_m", grenade_error_m);
        size("grenade_friend_m", grenade_friend_m);
        size("grenade_margin_s", grenade_margin_s);
        size("grenade_s", grenade_s);
        worth("bleed_worth", bleed_worth);
        part("bleed_patience", bleed_patience);
        size("bandage_s", bandage_s);
        size("aid_care", aid_care);
        part("fire_position", fire_position);
        part("path_cost", path_cost);
        size("taken_m", taken_m);
        size("same_place_m", same_place_m);
        worth("order_worth", order_worth);
        part("order_trust", order_trust);
        size("task_m", task_m);
        part("risk_spare", risk_spare);
        part("risk_any_cost", risk_any_cost);
        size("retreat_gain_m", retreat_gain_m);
        size("retreat_max_m", retreat_max_m);
        size("retreat_far_m", retreat_far_m);
        part("retreat_shame", retreat_shame);
        part("rival_share", rival_share);
        part("resolve", resolve);
        size("still_s", still_s);
        part("lane_from", lane_from);
        size("lane_m", lane_m);
        size("stuck_s", stuck_s);
        size("fresh_s", fresh_s);
        part("pinned_shot", pinned_shot);
        part("failed", failed);
        part("impulse", impulse);
        worth("freeze", freeze);
        float count = 0.0f;
        read("rejected_max", count, 1.0f, 50.0f);
        rejected_max = static_cast<std::size_t>(count);

        // Иначе лежать в поле оказалось бы опаснее, чем стоять.
        if (!(exposure_covered <= exposure_prone && exposure_prone <= exposure_crouching && exposure_covered <= exposure_raised)) {
            throw std::invalid_argument("решение: опасность поз должна идти по порядку");
        }
    }
};

struct WeaponNumbers {
    WeaponKind kind = WeaponKind::SmallArm;
    int magazine = 0;
    float range_m = 0.0f;
    float fragments_m = 0.0f;
    float fuze_s = 0.0f;
};

WeaponNumbers weapon_numbers(const WeaponType& weapon) {
    WeaponNumbers result{weapon.kind};
    const auto read = [&](const char* name) {
        const auto value = static_cast<float>(weapon.numbers.at(name).value);
        if (!(value > 0.0f)) throw std::invalid_argument("решение: у оружия " + weapon.name + " не подходит " + name);
        return value;
    };
    if (weapon.kind == WeaponKind::SmallArm) {
        result.magazine = static_cast<int>(read("magazine_rounds"));
        // У СВД в источнике есть только прицельная дальность.
        result.range_m = read(weapon.numbers.contains("effective_range_m") ? "effective_range_m" : "sighting_range_m");
    } else if (weapon.kind == WeaponKind::Grenade) {
        result.range_m = read("throw_distance_m");
        result.fragments_m = read("fragment_range_m");
        // Самый долгий запал: верхняя граница, а не середина.
        result.fuze_s = std::max(read("fuze_delay_s"), static_cast<float>(weapon.numbers.at("fuze_delay_s").max));
    }
    return result;
}

struct Phrases {
    const char* chosen;
    const char* rejected;
};

Phrases phrases(const Action& action) {
    switch (action.job) {
        case Job::None:
        case Job::Shelter:
            if (action.kind == ActionKind::Wait) return {"Не высовываюсь", "Не остаюсь внизу"};
            return action.stance == Stance::Prone ? Phrases{"Ложусь", "Не ложусь"} : Phrases{"Пригибаюсь", "Не пригибаюсь"};
        case Job::Watch: return {"Смотрю", "Не выглядываю"};
        case Job::Search: return {"Ищу врага", "Не ищу врага"};
        case Job::Fight: return {"Стреляю", "Не стреляю"};
        case Job::Suppress: return {"Прикрываю огнём", "Не прикрываю огнём"};
        case Job::Reload: return {"Перезаряжаюсь", "Не перезаряжаюсь"};
        case Job::Grenade: return {"Бросаю гранату", "Не бросаю гранату"};
        case Job::Aid: return {"Перевязываю раненого", "Не перевязываю раненого"};
        case Job::Bandage: return {"Перевязываюсь", "Не перевязываюсь"};
        case Job::TakeCover:
            return action.stance == Stance::Prone ? Phrases{"Ползу в укрытие", "Не ползу в укрытие"}
                                                  : Phrases{"Бегу в укрытие", "Не бегу в укрытие"};
        case Job::Obey: return {"Иду, куда приказано", "Не иду, куда приказано"};
        case Job::Retreat: return {"Отхожу", "Не отхожу"};
    }
    return {"", ""};
}

constexpr std::size_t argument_count = static_cast<std::size_t>(Argument::Cover) + 1;

// Одна запись в счёте дела. Единица это собственная жизнь.
struct Entry {
    Argument argument = Argument::Threat;
    float value = 0.0f;
    const char* note = "";  // увидит игрок
};

constexpr const char* impulse_note = "поддался порыву";
constexpr const char* resolve_note = "начатое доводит до конца";

struct Option {
    Action action;
    std::array<float, argument_count> sums{};
    std::vector<Entry> entries;

    void add(Argument argument, float value, const char* note) {
        if (value == 0.0f) return;
        sums[static_cast<std::size_t>(argument)] += value;
        entries.push_back({argument, value, note});
    }
    float score() const { return std::accumulate(sums.begin(), sums.end(), 0.0f); }
    std::vector<WeighedArgument> arguments() const {
        std::vector<WeighedArgument> result;
        for (std::size_t i = 0; i < sums.size(); ++i) {
            if (sums[i] != 0.0f) result.push_back({static_cast<Argument>(i), sums[i]});
        }
        return result;
    }
};

// Чем better лучше, чем worse: самая весомая разница в пользу выбранного.
const char* advantage(const Option& better, const Option& worse) {
    std::vector<Entry> gains;  // одинаковые слова у обоих вариантов это одна запись: насколько better выигрывает на ней
    const auto count = [&](const Option& option, float sign) {
        for (const Entry& e : option.entries) {
            const auto same = std::find_if(gains.begin(), gains.end(), [&](const Entry& g) {
                return g.argument == e.argument && std::string_view(g.note) == e.note;
            });
            if (same == gains.end()) gains.push_back({e.argument, sign * e.value, e.note});
            else same->value += sign * e.value;
        }
    };
    count(better, 1.0f);
    count(worse, -1.0f);
    const char* note = impulse_note;
    float most = 0.0f;
    for (const Entry& g : gains) {
        const auto i = static_cast<std::size_t>(g.argument);
        if (better.sums[i] > worse.sums[i] && g.value > most) most = g.value, note = g.note;
    }
    return note;
}

bool has(const std::vector<Protection>& list, Protection what) { return std::find(list.begin(), list.end(), what) != list.end(); }

bool saves(const std::vector<Protection>& gives, const Threat& threat) {
    return std::any_of(gives.begin(), gives.end(), [&](Protection p) { return has(threat.saved_by, p); });
}

// Мина под ногами: от неё не прячутся, её обходят.
bool is_underfoot(const Threat& threat) { return has(threat.saved_by, Protection::GoAround); }

// Свет осветительной мины: видно того, кто движется. Прячутся от него как от взгляда, но отвечать некому.
bool is_light(const Threat& threat) { return has(threat.saved_by, Protection::StandStill) && !is_underfoot(threat); }

float belief(const Threat& threat) { return unit(threat.danger) * unit(threat.confidence); }

bool can_answer(const Threat& threat) { return threat.can_respond == CanRespond::Yes || threat.can_respond == CanRespond::Sometimes; }

bool is_raised(ActionKind kind) { return kind == ActionKind::Peek || kind == ActionKind::Shoot || kind == ActionKind::ThrowGrenade; }

bool out_of_action(const Contact& contact) { return contact.condition && *contact.condition != Condition::Active; }

// Одно решение одного бойца.
//
// Дело держится: пока начатый шаг идёт и не случилось ничего важного, боец не передумывает (interrupted).
// Случилось или шаг кончился: сравнивает дела по исходу за ближайшие секунды. Мера одна: чего стоит дело против шанса выбыть.
class Mindset {
public:
    Mindset(const Numbers& numbers, const std::vector<WeaponNumbers>& weapons, const DecisionInput& input)
        : n_(numbers), weapons_(weapons), in_(input), self_(input.self), traits_(input.character), state_(input.state), me_(outlook(input.character, input.state)) {
        running_ = in_.activity.phase == ActionPhase::Running;
        for (const CoverSpot& spot : in_.covers) {
            if (spot.is_current) here_ = &spot;
        }
        see_threats();
        for (const Contact& c : in_.knowledge.contacts) {
            if (is_friend(c) && !out_of_action(c)) friends_ = std::max(friends_, unit(c.confidence));
            // Выстрел оттуда, откуда грозит опасность, слышал только что.
            if (!c.subject && !is_friend(c) && worst_ && worst_->source && *worst_->source == c.last_position) {
                just_fired_at_ = just_fired_at_ || age_s(c) <= n_.fresh_s;
            }
        }
        weigh_himself();
        take_stock();
    }

    Decision decide() {
        shelter();
        watch();
        fight();
        suppress();
        reload();
        throw_grenade();
        bandage();
        aid();
        take_cover();
        obey();
        retreat();
        weigh_close_enemy();
        break_down();
        const Option* busy = running_ && !interrupted() ? current() : nullptr;
        if (busy) return answer(stand_by(*busy), true);
        keep_resolve();
        learn_from_failure();
        act_on_impulse();
        const Option& best = *std::max_element(options_.begin(), options_.end(), [](const Option& a, const Option& b) { return a.score() < b.score(); });
        return answer(best, &best == current());
    }

private:
    // --- Что у него на уме ---

    void see_threats() {
        for (const Threat& threat : in_.knowledge.threats) {
            const float b = belief(threat);
            if (is_underfoot(threat)) {
                underfoot_ = std::max(underfoot_, b);
                continue;
            }
            if (is_light(threat)) {
                lit_ = std::max(lit_, b);
                continue;
            }
            if (!worst_ || b > belief(*worst_)) worst_ = &threat;
            if (threat.can_respond == CanRespond::No && threat.time_to_react_s) {
                incoming_ = true;
                burst_in_s_ = std::min(burst_in_s_, std::max(*threat.time_to_react_s, 0.1f));
            }
        }
    }

    // Во сколько раз он отличается от среднего там, где важно это качество. Одна мера на все дела.
    float tilt(float quality) const { return factor(quality, n_.trait_spread); }

    // Качества решают, во сколько он ценит опасность, приказ и своих.
    void weigh_himself() {
        care_ = 1.0f / tilt(me_.daring);
        if (in_.order.kind != OrderKind::None) {
            order_ = n_.order_worth * tilt(me_.duty);
            trust_ = order_ * n_.order_trust * (unit(state_.trust_in_commander) - 0.5f);
            if (in_.order.risk == RiskLimit::SparePeople) risk_limit_ = n_.risk_spare;
            if (in_.order.risk == RiskLimit::AtAnyCost) risk_limit_ = -n_.risk_any_cost;
        }
        friend_worth_ = n_.friend_worth * tilt(traits_.care);
        caution_ = tilt(0.5f * (me_.duty + me_.grasp));
        // Прижатому опасность подняться кажется больше. Опытный помнит, что из укрытия видна одна голова.
        const float over = std::max(0.0f, state_.suppression - n_.pinned_free) / (1.0f - n_.pinned_free);
        pinned_ = 1.0f + n_.pinned * over / tilt(me_.grasp);
    }

    void take_stock() {
        if (self_.loadout.weapon.value < weapons_.size() && weapons_[self_.loadout.weapon.value].kind == WeaponKind::SmallArm) {
            gun_ = &weapons_[self_.loadout.weapon.value];
            const float from = n_.thrift_magazines * static_cast<float>(gun_->magazine);
            thrift_ = 1.0f - unit(static_cast<float>(self_.loadout.rounds_loaded + self_.loadout.rounds_spare) / from);
        }
        if (self_.loadout.grenade.value < weapons_.size() && weapons_[self_.loadout.grenade.value].kind == WeaponKind::Grenade) {
            grenade_ = &weapons_[self_.loadout.grenade.value];
        }
    }

    // Свой это с той же стороны, что и он сам. Не понял, чей: ни свой, ни чужой.
    bool is_friend(const Contact& c) const { return c.side && *c.side == self_.side; }
    bool is_foe(const Contact& c) const { return c.side && *c.side != self_.side; }
    bool doing(ActionKind kind) const { return running_ && in_.activity.action.kind == kind; }
    float age_s(const Contact& c) const { return static_cast<float>(in_.clock.tick - c.last_noticed) * in_.clock.dt(); }
    // Кого только слышал, того не видит, как бы недавно это ни было.
    bool is_seen(const Contact& c) const { return c.subject && age_s(c) <= n_.seen_s; }
    // Сколько уже сидит внизу и не смотрит.
    float waited_s() const { return doing(ActionKind::Wait) ? in_.activity.elapsed_s : 0.0f; }

    // --- Опасность: шанс выбыть ---

    bool covered_from(const Threat& threat, Stance stance, const CoverSpot* spot) const {
        return spot && stance >= spot->stance && saves(spot->gives, threat);
    }

    float stance_exposure(Stance stance) const {
        return stance == Stance::Standing ? 1.0f : stance == Stance::Crouching ? n_.exposure_crouching : n_.exposure_prone;
    }

    float exposure(const Threat& threat, Stance stance, bool raised, const CoverSpot* spot) const {
        // Поднимается он из укрытия, а не из той позы, в которой оно закрывает: в окопе под минами это разные позы.
        if (!covered_from(threat, raised && spot ? spot->stance : stance, spot)) return stance_exposure(stance);
        // Внизу тоже лучше лежать, чем стоять: укрытие закрывает не всё.
        // Не знает, что из этой позы видно поверх: встанет в рост, и укрытие почти не поможет.
        if (raised && !spot->can_return_fire && !has(spot->gives, Protection::Trench)) return 1.0f;
        return raised ? n_.exposure_raised : n_.exposure_covered * stance_exposure(stance);
    }

    // 0..1: насколько опасно быть в этой позе в этом месте.
    float risk(Stance stance, bool raised, const CoverSpot* spot) const {
        float most = 0.0f, sum = 0.0f;
        for (const Threat& threat : in_.knowledge.threats) {
            if (is_underfoot(threat)) continue;
            const float r = belief(threat) * exposure(threat, stance, raised, spot);
            most = std::max(most, r);
            sum += r;
        }
        return unit(most + n_.threat_crowd * (sum - most));
    }

    // Худшая угроза не достаёт, пока он внизу.
    bool is_covered() const { return !worst_ || covered_from(*worst_, self_.pose.stance, here_); }

    bool in_danger() const { return worst_ && belief(*worst_) > n_.danger_from; }

    // В какой позе здесь безопаснее всего. Без нужды не ложится.
    Stance safest_stance() const {
        Stance best = self_.pose.stance;
        float least = risk(best, false, here_);
        for (const Stance stance : {Stance::Crouching, Stance::Prone}) {
            const float r = risk(stance, false, here_);
            if (r < least - n_.comfort) best = stance, least = r;
        }
        return best;
    }

    float rate(Stance stance, bool raised, const CoverSpot* spot) const { return n_.hit_rate * risk(stance, raised, spot); }
    float resting_rate() const { return rate(safest_stance(), false, here_); }

    // Насколько далеко вперёд он думает. Опытный дальше; испуганный видит только ближайшие секунды.
    // Летит мина: всё решится, когда она упадёт.
    float horizon_s() const {
        const float far = n_.horizon_s * tilt(me_.grasp);
        return std::min(far, burst_in_s_);
    }

    // Исход дела: seconds он рискует с шансом busy в секунду, остальное время лежит там, где оказался.
    void weigh_danger(Option& option, float seconds, float busy, float rest, const char* note) const {
        const float ahead = horizon_s(), first = std::min(seconds, ahead);
        const float out = 1.0f - std::exp(-busy * first - rest * (ahead - first));
        option.add(Argument::Threat, -care_ * out, note);
        option.add(Argument::RiskLimit, -care_ * out * risk_limit_, risk_limit_ > 0.0f ? "велено беречь людей" : "велено любой ценой");
    }

    // Подняться над укрытием на seconds: общее для «выглянуть», «стрелять» и «бросить».
    void weigh_rising(Option& option, float seconds) const {
        // Ниже, чем сейчас, действие его не опустит: кто стоит, тот стоя и стреляет. Меньшая поза выше.
        const float up = rate(std::min(option.action.stance, self_.pose.stance), true, here_), down = resting_rate();
        weigh_danger(option, seconds, up, down, "высунуться опасно");
        if (pinned_ > 1.0f) option.add(Argument::State, -care_ * (pinned_ - 1.0f) * (chance_within(up, seconds) + n_.pinned_shot * state_.suppression), "прижат огнём");
        if (incoming_) option.add(Argument::Threat, -care_, "летит мина");
        if (lit_ > 0.0f) option.add(Argument::Threat, -care_ * chance_within(n_.hit_rate * lit_, seconds), "светло, видно как днём");
    }

    // Помнит, что там уже кто-то есть, живой или нет: двое на одном месте не поместятся.
    bool is_taken(Vec3 place) const {
        return std::any_of(in_.knowledge.contacts.begin(), in_.knowledge.contacts.end(), [&](const Contact& c) {
            return c.subject && c.confidence >= n_.friend_known_from && c.position_error_m <= n_.friend_error_m &&
                   flat_distance(c.last_position, place) < n_.taken_m;
        });
    }

    // --- Приказ ---

    void weigh_order(Option& option, float share, const char* note) const {
        option.add(Argument::Order, order_ * share, note);
        // Кто не верит, того этот довод толкает против приказа, что бы он ни решал.
        option.add(Argument::Trust, trust_ * share, trust_ > 0.0f ? "командиру верит" : "командиру не верит");
    }

    bool inside_order(Vec3 place) const { return flat_distance(place, in_.order.place) <= std::max(in_.order.radius_m, n_.same_place_m); }

    bool must_go() const {
        switch (in_.order.kind) {
            case OrderKind::None:
            case OrderKind::Cover: return false;  // место это сектор, идти туда не надо
            default: return !inside_order(self_.pose.position);
        }
    }

    bool must_watch() const {
        return in_.order.kind == OrderKind::Hold || in_.order.kind == OrderKind::Cover || in_.order.kind == OrderKind::Scout;
    }

    // Уйти с места, которое приказано держать.
    void weigh_leaving(Option& option) const {
        const bool taken = in_.order.kind == OrderKind::Take;  // занял рубеж: теперь это его место
        if ((taken || in_.order.kind == OrderKind::Hold) && !inside_order(option.action.target) && inside_order(self_.pose.position)) {
            weigh_order(option, -1.0f, taken ? "рубеж взят, держит его" : "приказано держать место");
            return;
        }
        // Укрыться можно, но не уходя от дела: чем дальше уводит, тем хуже.
        const float metres = flat_distance(option.action.target, self_.pose.position);
        if (in_.order.kind == OrderKind::Cover) {
            weigh_order(option, -unit(metres / n_.task_m), "прикрывать надо отсюда");
        } else if (must_go()) {
            const float away = flat_distance(option.action.target, in_.order.place) - flat_distance(self_.pose.position, in_.order.place);
            if (away > 0.0f) weigh_order(option, -unit(away / n_.task_m), "это уводит от приказа");
        }
    }

    // --- Свои и неопознанные ---

    // Бережёт и раненого своего, но не погибшего. Кого почти забыл, того не учитывает.
    bool may_be_hurt(const Contact& c) const {
        return is_friend(c) && c.confidence >= n_.friend_known_from && !(c.condition && *c.condition == Condition::Dead);
    }

    // Чем хуже помнит место, тем шире берёт, но до предела: иначе давно виденный сосед запретил бы стрелять вовсе.
    float doubt_m(const Contact& c) const { return std::min(c.position_error_m, n_.friend_error_m); }

    // Свой между ним и целью или за ней. Судит по тому, где своих помнит, и может ошибиться.
    // 0..1: давно виденный сосед мог уйти куда угодно, и застать его именно на этой линии шанс невелик.
    float friend_in_line(Vec3 target) const {
        float chance = 0.0f;
        for (const Contact& c : in_.knowledge.contacts) {
            if (may_be_hurt(c)) chance = std::max(chance, struck_share(c, target));
        }
        // Своих в поле он может и не видеть: о них сказал командир.
        for (const OwnWay& way : in_.own_at) {
            if (!is_only_told(way)) continue;
            chance = std::max(chance, told_share(way, target));
        }
        return chance;
    }

    // Знает о нём только со слов. Кого видит сам, про того верит глазам.
    bool is_only_told(const OwnWay& way) const {
        return way.who != self_.id && std::ranges::none_of(in_.knowledge.contacts, [&](const Contact& c) { return c.subject == way.who && is_seen(c); });
    }

    // Сказано «там свои»: вся полоса их, вместе с ошибкой того, кто сказал. Точного места никто не знает, поэтому через неё не бьёт.
    float told_share(const OwnWay& way, Vec3 target) const {
        const Vec3 crossing = way.nearest_to_line(self_.pose.position, target);
        const Vec3 step = target - self_.pose.position, to = crossing - self_.pose.position;
        const float far = flat_distance(target, self_.pose.position);
        if (far <= 0.0f) return 0.0f;
        const float along = (to.x * step.x + to.y * step.y) / far, aside = std::abs(to.x * step.y - to.y * step.x) / far;
        if (along <= 0.0f || along >= far + n_.line_beyond_m || aside >= std::min(along, n_.line_friend_m + way.error_m)) return 0.0f;
        return along > far ? unit(far / n_.sure_hit_m) : sees_at(target) ? 0.0f : 1.0f;
    }

    // Насколько похоже, что пуля по цели достанется этому человеку.
    float struck_share(const Contact& c, Vec3 target) const {
        if (!in_line(c, target)) return 0.0f;
        const float far = flat_distance(target, self_.pose.position);
        // Ближе цели: врага видно, а этого перед ним нет, значит, он не на линии.
        if (flat_distance(c.last_position, self_.pose.position) < far) return sees_at(target) && !is_seen(c) ? 0.0f : on_line(c, target);
        // За целью: туда летит только промах, а в упор промахнуться трудно.
        return on_line(c, target) * unit(far / n_.sure_hit_m);
    }

    bool sees_at(Vec3 place) const {
        const Contact* there = contact_at(place);
        return there && is_seen(*there);
    }

    // Где сосед на самом деле, боец знает с ошибкой. Какая доля мест, где тот может быть, опасно близко к линии.
    float on_line(const Contact& c, Vec3 target) const {
        const bool lies = c.condition && *c.condition != Condition::Active;  // упавший никуда не ушёл
        const float error = std::clamp(lies ? 0.0f : c.position_error_m, 0.1f, 1000.0f);
        const Vec3 step = target - self_.pose.position, to = c.last_position - self_.pose.position;
        const float aside = std::abs(to.x * step.y - to.y * step.x) / flat_distance(target, self_.pose.position);
        const float overlap = std::min(aside + error, n_.line_friend_m) - std::max(aside - error, -n_.line_friend_m);
        return unit(overlap / (2.0f * error));
    }

    bool in_line(const Contact& c, Vec3 target) const {
        const Vec3 step = target - self_.pose.position;
        const float far = flat_distance(target, self_.pose.position);
        if (far <= 0.0f) return false;
        const Vec3 to = c.last_position - self_.pose.position;
        const float along = (to.x * step.x + to.y * step.y) / far;
        const float aside = std::abs(to.x * step.y - to.y * step.x) / far;
        return along > 0.0f && along < far + n_.line_beyond_m && aside < n_.line_friend_m + doubt_m(c);
    }

    // Насколько похоже, что неопознанный свой. Рядом с ним знакомый свой: больше похоже, знакомый враг: меньше.
    // Стреляет по нему самому: почти наверняка враг, хотя бывает и ошибка.
    float may_be_own(const Contact& c) const {
        if (c.side) return is_friend(c) ? 1.0f : 0.0f;
        float own = n_.unknown_own;
        float friend_m = n_.unknown_near_m, foe_m = n_.unknown_near_m;
        for (const Contact& other : in_.knowledge.contacts) {
            if (!other.side || other.confidence < n_.friend_known_from) continue;
            float& nearest = is_friend(other) ? friend_m : foe_m;
            nearest = std::min(nearest, flat_distance(other.last_position, c.last_position));
        }
        own = unit(own + n_.unknown_near * (foe_m - friend_m) / n_.unknown_near_m);
        // Чья была пуля, он мог и ошибиться: уверенность проходит, сначала медленно. Кто с тех пор затих, тот, может быть, уже выбыл.
        if (c.fired_at_me && !c.still_since) {
            const float passed = unit(static_cast<float>(in_.clock.tick - *c.fired_at_me) * in_.clock.dt() / n_.fired_at_me_s);
            own *= n_.unknown_fired + (1.0f - n_.unknown_fired) * passed * passed;
        }
        return own;
    }

    // Самый похожий на своего из неопознанных там, куда полетит пуля или осколки. Саму цель считает отдельно.
    template <class Endangered>
    float unknown_at_risk(const Contact* target, Endangered endangered) const {
        float own = 0.0f;
        for (const Contact& c : in_.knowledge.contacts) {
            if (c.side || &c == target || c.confidence < n_.friend_known_from || out_of_action(c)) continue;
            own = std::max(own, may_be_own(c) * unit(c.confidence) * static_cast<float>(endangered(c)));
        }
        return own;
    }

    const Contact* contact_at(Vec3 place) const {
        for (const Contact& c : in_.knowledge.contacts) {
            if (c.last_position == place) return &c;
        }
        return nullptr;
    }

    // Помнит врага там, где стоит сам, а его не видно: значит, ушёл. Под ноги себе не стреляет.
    bool not_there(const Contact& c) const { return !is_seen(c) && (c.gone_since || flat_distance(c.last_position, self_.pose.position) < n_.empty_m); }

    bool friend_near(Vec3 burst) const {
        const auto comes_near = [&](const OwnWay& way) { return is_only_told(way) && flat_distance(way.nearest(burst), burst) < n_.grenade_friend_m; };
        if (std::ranges::any_of(in_.own_at, comes_near)) return true;
        return std::any_of(in_.knowledge.contacts.begin(), in_.knowledge.contacts.end(), [&](const Contact& c) {
            return may_be_hurt(c) && flat_distance(c.last_position, burst) < n_.grenade_friend_m + doubt_m(c);
        });
    }

    // Там, куда полетит пуля или осколки, может быть свой, которого он не узнал. Саму цель сюда не считает.
    float unknown_in_line(const Contact* target, Vec3 place) const {
        return unknown_at_risk(target, [&](const Contact& c) { return struck_share(c, place); });
    }

    float unknown_near(const Contact* target, Vec3 burst) const {
        return unknown_at_risk(target, [&](const Contact& c) { return flat_distance(c.last_position, burst) < n_.grenade_friend_m + doubt_m(c); });
    }

    // Отсюда туда уже целился, и пулю что-то заслонило. Чуть в стороне от того места, для него то же самое.
    bool is_shot_blocked(Vec3 place) const {
        return std::any_of(in_.blocked_shots.begin(), in_.blocked_shots.end(),
                           [&](Vec3 blocked) { return flat_distance(blocked, place) < n_.same_target_m; });
    }

    // Насколько цель в стороне от начатой стрельбы. Дальность на слух он знает плохо, а целится всё равно туда же.
    float aside_m(Vec3 target) const {
        const Vec3 to = target - self_.pose.position, aim = in_.activity.action.target - self_.pose.position;
        const float far = std::hypot(aim.x, aim.y);
        if (far <= 0.0f || to.x * aim.x + to.y * aim.y <= 0.0f) return flat_distance(target, in_.activity.action.target);
        return std::abs(to.x * aim.y - to.y * aim.x) / far;
    }

    // Чего стоит задеть своего: это цена, а не запрет. Враг вплотную может её перевесить.
    void weigh_friends(Option& option, float friends, float unknown, float own) const {
        option.add(Argument::Knowledge, -friend_worth_ * friends, friends > 0.5f ? "там свои" : "там могут быть свои");
        option.add(Argument::Knowledge, -friend_worth_ * caution_ * unknown, "там могут быть свои");
        option.add(Argument::Knowledge, -friend_worth_ * caution_ * own, "не понял, чей он");
    }

    // --- Дела ---

    Option& make(Job job, Action action) {
        action.job = job;
        Option option;
        option.action = action;
        options_.push_back(option);
        return options_.back();
    }

    // Бросил гранату и ждёт взрыва. Если перед этим ложился, точка броска перешла из того действия.
    bool awaits_burst() const {
        const Action& a = in_.activity.action;
        const bool thrown = a.kind == ActionKind::ThrowGrenade && (in_.activity.phase == ActionPhase::Done || (running_ && in_.activity.grenade == GrenadeIn::Air));
        const bool lying = (doing(ActionKind::Wait) || a.kind == ActionKind::ChangeStance) && a.target != Vec3{};
        return thrown || (lying && waited_s() < (grenade_ ? grenade_->fuze_s + n_.grenade_margin_s : 0.0f));
    }

    void shelter() {
        const bool burst_ahead = awaits_burst();
        const Stance best = burst_ahead && !self_.pose.exposed && is_covered() ? self_.pose.stance : safest_stance();
        const bool settled = best == self_.pose.stance && !self_.pose.exposed;
        Option& option = make(Job::Shelter, {settled ? ActionKind::Wait : ActionKind::ChangeStance, {}, best});
        if (burst_ahead) option.action.target = in_.activity.action.target;
        weigh_danger(option, 0.0f, 0.0f, rate(best, false, here_), is_covered() ? "и здесь достанут" : "укрыться тут негде");
        if (burst_ahead) option.add(Argument::Threat, 2.0f * care_, "сейчас рванёт граната");
    }

    Vec3 towards(const Threat& threat) const { return threat.source ? *threat.source : self_.pose.position + threat.direction * n_.look_ahead_m; }

    // Пока он смотрит туда, там тихо, а враг дал о себе знать совсем в другом месте. Насколько точно он понял место, он учитывает:
    // иначе вертел бы головой на каждый шорох того же врага.
    const Contact* appeared_elsewhere(Vec3 place) const {
        const Contact* latest = nullptr;
        for (const Contact& c : in_.knowledge.contacts) {
            if (is_friend(c) || out_of_action(c) || age_s(c) >= in_.activity.elapsed_s) continue;
            if (flat_distance(c.last_position, place) < n_.look_turn_m + 2.0f * c.position_error_m) return nullptr;
            if (!latest || c.last_noticed > latest->last_noticed) latest = &c;
        }
        return latest;
    }

    // Враг, которого на прежнем месте уже нет. Из нескольких последний потерянный.
    const Contact* lost() const {
        const Contact* latest = nullptr;
        for (const Contact& c : in_.knowledge.contacts) {
            if (is_friend(c) || !c.gone_since || gone_s(c) > n_.search_s) continue;
            if (!latest || *c.gone_since > *latest->gone_since) latest = &c;
        }
        return latest;
    }

    float gone_s(const Contact& c) const { return static_cast<float>(in_.clock.tick - *c.gone_since) * in_.clock.dt(); }

    // Ищет только тогда, когда не занят врагом, про которого знает, где он.
    bool is_searching() const { return lost() && !in_danger_now() && !just_fired_at_; }

    bool in_danger_now() const {
        return std::any_of(in_.knowledge.contacts.begin(), in_.knowledge.contacts.end(), [&](const Contact& c) { return is_foe(c) && is_seen(c) && !out_of_action(c); });
    }

    // Вправо, влево, дальше вправо: вокруг места, где видел его последний раз.
    Vec3 search_place(const Contact& c) const {
        const int turn = static_cast<int>(gone_s(c) / n_.search_look_s) + 1;
        const float angle = n_.search_step * static_cast<float>((turn + 1) / 2) * (turn % 2 == 1 ? 1.0f : -1.0f);
        const Vec3 way = c.last_position - self_.pose.position;
        return self_.pose.position + Vec3{way.x * std::cos(angle) - way.y * std::sin(angle), way.x * std::sin(angle) + way.y * std::cos(angle), way.z};
    }

    Vec3 where_to_look() const {
        if (is_searching()) return search_place(*lost());
        if (doing(ActionKind::Peek)) {  // начал смотреть туда: досмотрит, если враг не объявился в другом месте
            const Contact* other = appeared_elsewhere(in_.activity.action.target);
            return other ? other->last_position : in_.activity.action.target;
        }
        if (worst_ && (can_answer(*worst_) || in_.order.kind != OrderKind::Cover)) return towards(*worst_);
        if (in_.order.kind == OrderKind::Cover) return in_.order.place;
        if (in_.order.watch) return *in_.order.watch;
        const Contact* best = nullptr;
        for (const Contact& c : in_.knowledge.contacts) {
            if (!is_friend(c) && !out_of_action(c) && (!best || c.confidence > best->confidence)) best = &c;
        }
        if (best) return best->last_position;
        return self_.pose.position + Vec3{std::cos(self_.pose.facing_rad), std::sin(self_.pose.facing_rad), 0.0f} * n_.look_ahead_m;
    }

    // Поза, из которой он поднимается.
    Stance rising_stance() const {
        if (here_) return here_->can_return_fire ? here_->stance : Stance::Standing;
        return in_danger() ? Stance::Prone : self_.pose.stance == Stance::Prone ? Stance::Crouching : self_.pose.stance;
    }

    // Смотрит ради того, чего не знает: чем дольше не смотрел, тем больше могло перемениться. Ищет, пока не нашёл.
    void watch() {
        const bool searching = is_searching();
        Option& option = make(searching ? Job::Search : Job::Watch, {ActionKind::Peek, where_to_look(), rising_stance()});
        weigh_rising(option, n_.look_s);
        const float patience = n_.patience_s / tilt(me_.daring) / (must_watch() ? n_.watch_duty : 1.0f);
        // Начал смотреть: ещё не знает. Насмотрелся: нового там пока нет.
        const float unknown = searching || doing(ActionKind::Peek) || !in_danger() ? 1.0f : 1.0f - std::exp(-waited_s() / patience);
        const float worth = n_.watch_worth * unknown * (sees_foe() ? n_.watch_seen : 1.0f);
        option.add(Argument::Knowledge, worth, searching ? "там его уже нет, ищу" : "надо понять, что там");
        option.add(Argument::Character, (tilt(traits_.observation) - 1.0f) * worth,
                   traits_.observation > 0.5f ? "привык всё замечать" : "наблюдать не привык");
    }

    // Насколько верит, что тот ещё воюет. Кто давно не шевелится и не стреляет, скорее всего, уже выбыл.
    float alive(const Contact& c) const {
        const float still = c.still_since ? static_cast<float>(in_.clock.tick - *c.still_since) * in_.clock.dt() : 0.0f;
        return unit(c.confidence) * std::exp(-still / n_.still_s);
    }

    // Шанс, что эта очередь выведет врага из боя: вплотную почти верный, издали малый, по памяти ещё меньше.
    // Новичку и безнадёжный выстрел кажется годным, опытный зря не высунется.
    float kill_chance(const Contact& c) const {
        const float far = flat_distance(c.last_position, self_.pose.position);
        const float near = 1.0f - unit(far / n_.sure_hit_m), share = far / gun_->range_m;
        const float aim = (n_.kill_far + (n_.kill_near - n_.kill_far) * near) / (1.0f + share * share) * (1.0f - n_.shaken_aim * state_.suppression);
        return std::pow(alive(c) * aim * (is_seen(c) ? 1.0f : c.there * n_.guess_share * std::exp(-age_s(c) / n_.guess_s)), tilt(me_.grasp));
    }

    // 0..1: насколько близко враг, который может дойти до него и убить, где бы он ни лежал.
    float closeness(const Contact& c) const {
        if (!is_foe(c) || out_of_action(c) || not_there(c)) return 0.0f;
        return alive(c) * unit(1.0f - flat_distance(c.last_position, self_.pose.position) / n_.rush_m);
    }

    void fight() {
        if (!gun_ || self_.loadout.rounds_loaded <= 0) return;
        const Contact* target = nullptr;
        float best = -std::numeric_limits<float>::max();
        for (const Contact& c : in_.knowledge.contacts) {
            const bool may = is_foe(c) || (!c.side && c.fired_at_me);
            if (!may || out_of_action(c) || not_there(c)) continue;
            if (!is_seen(c) && (is_shot_blocked(c.last_position) || sees_foe())) continue;
            const float value = kill_chance(c) * (n_.foe_worth + care_ * closeness(c)) - friend_worth_ * (friend_in_line(c.last_position) + caution_ * (unknown_in_line(&c, c.last_position) + may_be_own(c))) +
                                (doing(ActionKind::Shoot) && aside_m(c.last_position) < n_.same_target_m + c.position_error_m ? n_.resolve : 0.0f);
            if (value > best) best = value, target = &c;
        }
        if (!target) return;
        Action action{ActionKind::Shoot, target->last_position, rising_stance(), target->stance};  // каким запомнил, таким и представляет
        Option& option = make(Job::Fight, action);
        const bool seen = is_seen(*target);
        weigh_rising(option, n_.shoot_s);
        killed_ = kill_chance(*target);
        option.add(Argument::Knowledge, killed_ * n_.foe_worth, seen ? "вижу врага" : "враг где-то там");
        option.add(Argument::Character, killed_ * (tilt(me_.daring) - 1.0f), me_.daring > 0.5f ? "не любит ждать" : "сам не начинает");
        weigh_friends(option, friend_in_line(target->last_position), unknown_in_line(target, target->last_position), may_be_own(*target));
        if (in_.order.kind == OrderKind::Cover && seen && in_sector(*target)) weigh_order(option, 1.0f, "приказано прикрыть");
        if (!seen) option.add(Argument::Supplies, -killed_ * thrift_, "берегу патроны");
    }

    // --- Прикрыть огнём ---

    bool sees_foe() const {
        return std::ranges::any_of(in_.knowledge.contacts, [&](const Contact& c) { return is_foe(c) && is_seen(c) && !out_of_action(c); });
    }

    // Там ли он, куда велено бить, или рядом: врагов обычно несколько, и командир назвал ближнего к себе.
    // Чем хуже боец помнит место, тем шире берёт.
    bool in_sector(const Contact& c) const {
        return flat_distance(c.last_position, in_.order.place) <= in_.order.radius_m + n_.cover_near_m + c.position_error_m;
    }

    // Куда бить, прикрывая, и что этому мешает.
    struct CoverTarget {
        const Contact* enemy = nullptr;
        Vec3 place;
        float friends = 0.0f;  // 0..1: насколько похоже, что на линии огня известный свой
        float own = 0.0f;      // то же про самого врага: командир на слух тоже мог принять своего за врага
        float unknown = 0.0f;  // и про неопознанных на линии
        bool blocked = false;
    };
    float obstacle(const CoverTarget& t) const { return friend_worth_ * (t.friends + caution_ * (t.own + t.unknown)) + (t.blocked ? 1.0f : 0.0f); }

    // Из тех, кого помнит там, берёт того, по кому бить мешает меньше всего, из одинаковых последнего замеченного.
    // Никого там не помнит: бьёт, только если командир сказал, что враг там. Иначе в пустое место не стреляет, только смотрит.
    CoverTarget best_cover_target() const {
        CoverTarget best;
        for (const Contact& c : in_.knowledge.contacts) {
            if (is_friend(c) || out_of_action(c) || not_there(c) || !in_sector(c)) continue;
            // Знает место точнее, чем назвал командир: бьёт, куда помнит.
            const Vec3 place = c.position_error_m <= in_.order.radius_m ? c.last_position : in_.order.place;
            const CoverTarget each{&c, place, friend_in_line(place), may_be_own(c), unknown_in_line(&c, place), !is_seen(c) && is_shot_blocked(place)};
            const float worse = best.enemy ? obstacle(each) - obstacle(best) : -1.0f;
            if (worse < 0.0f || (worse == 0.0f && c.last_noticed > best.enemy->last_noticed)) best = each;
        }
        if (!best.enemy && in_.order.watch) {
            best = clear_lane(*in_.order.watch);
        }
        // Мешает сосед: прижимает тот же окоп левее или правее, где соседа нет.
        if (best.enemy && in_.order.watch && !is_seen(*best.enemy) && obstacle(best) > n_.lane_from) {
            const CoverTarget aside = clear_lane(*in_.order.watch);
            if (obstacle(aside) < obstacle(best)) best = aside;
        }
        return best;
    }
    CoverTarget clear_lane(Vec3 place) const {
        const Vec3 way = place - self_.pose.position;
        const float far = flat_distance(place, self_.pose.position);
        const Vec3 right = far > 0.0f ? Vec3{way.y / far, -way.x / far, 0.0f} : Vec3{};
        CoverTarget best;
        for (const float step : {0.0f, 1.0f, -1.0f, 2.0f, -2.0f}) {
            const Vec3 aim = place + right * (step * n_.lane_m);
            const CoverTarget each{nullptr, aim, friend_in_line(aim), 0.0f, unknown_in_line(nullptr, aim), is_shot_blocked(aim)};
            if (step == 0.0f || obstacle(each) < obstacle(best) - n_.lane_from) best = each;
        }
        return best;
    }

    // Из того места недавно кто-то подавал признаки жизни.
    bool is_sector_lively() const {
        return std::ranges::any_of(in_.knowledge.contacts, [&](const Contact& c) {
            return !is_friend(c) && !out_of_action(c) && !c.still_since && in_sector(c) && age_s(c) <= n_.cover_calm_s;
        });
    }

    // Приказано прижать врага: бьёт по месту, даже если никого не видно. Последний магазин оставляет себе.
    void suppress() {
        if (in_.order.kind != OrderKind::Cover || !gun_ || self_.loadout.rounds_loaded <= 0) return;
        if (self_.loadout.rounds_loaded + self_.loadout.rounds_spare <= gun_->magazine) return;
        const CoverTarget target = best_cover_target();
        if (!target.enemy && !in_.order.watch) return;
        const bool first = !in_.since_shot_s || *in_.since_shot_s > n_.cover_calm_s, lively = first || is_sector_lively();
        Action action{ActionKind::Shoot, target.place, rising_stance(), target.enemy ? target.enemy->stance : std::nullopt};
        action.rounds = lively && thrift_ <= 0.0f ? static_cast<std::uint32_t>(n_.cover_burst) : 1u;
        Option& option = make(Job::Suppress, action);
        weigh_rising(option, n_.shoot_s);
        // Враг подаёт признаки жизни: бьёт часто. Притих: хватит редких одиночных.
        const float pause = n_.pause_s / (lively ? 1.0f : n_.cover_quiet_share);
        const float due = in_.since_shot_s && !doing(ActionKind::Shoot) ? unit(*in_.since_shot_s / pause) : 1.0f;
        weigh_order(option, due, "приказано прикрыть");
        weigh_friends(option, target.friends, target.unknown, target.own);
        if (target.blocked) option.add(Argument::Knowledge, -1.0f, "отсюда туда не попасть");
    }

    void reload() {
        if (!gun_ || self_.loadout.rounds_spare <= 0 || self_.loadout.rounds_loaded >= gun_->magazine) return;
        const bool empty = self_.loadout.rounds_loaded <= 0;
        const bool low = static_cast<float>(self_.loadout.rounds_loaded) < n_.reload_low_share * static_cast<float>(gun_->magazine);
        if (!empty && !low) return;
        Option& option = make(Job::Reload, {ActionKind::Reload, {}, self_.pose.stance});
        weigh_danger(option, horizon_s(), rate(option.action.stance, false, here_), 0.0f, "здесь опасно");
        option.add(Argument::Supplies, empty ? n_.reload_empty : n_.reload_low, empty ? "магазин пуст" : "магазин почти пуст");
    }

    // Граната в руке, кольцо выдернуто, назад её не положишь. Передумает, только если к месту взрыва вышел свой или неопознанный.
    bool is_throwing() const {
        const Vec3 burst = in_.activity.action.target;
        return doing(ActionKind::ThrowGrenade) && in_.activity.grenade == GrenadeIn::Hand && !friend_near(burst) && unknown_near(nullptr, burst) <= 0.0f;
    }

    void throw_grenade() {
        if (!grenade_ || self_.loadout.grenades <= 0) return;
        const Contact* target = nullptr;
        for (const Contact& c : in_.knowledge.contacts) {
            if (!is_foe(c) || out_of_action(c) || not_there(c) || flat_distance(c.last_position, self_.pose.position) > grenade_->range_m) continue;
            if (!is_seen(c) && closeness(c) <= 0.0f) continue;  // наугад далеко не бросает: там могут быть свои
            if (!target || throw_worth(c) > throw_worth(*target)) target = &c;
        }
        // Врага не видно, но окоп рядом и его велено держать под огнём: граната туда перед рывком.
        const bool blind = !target && in_.order.kind == OrderKind::Cover && in_.order.watch && flat_distance(*in_.order.watch, self_.pose.position) <= std::min(n_.blind_m, grenade_->range_m);
        if (!target && !is_throwing() && !blind) return;
        // Лёжа не бросают: опасность считает сразу для той позы, до которой придётся подняться.
        const Vec3 place = is_throwing() ? in_.activity.action.target : blind ? *in_.order.watch : target->last_position;
        Option& option = make(Job::Grenade, {ActionKind::ThrowGrenade, place, std::min(rising_stance(), Stance::Crouching)});
        weigh_rising(option, n_.grenade_s);
        if (is_throwing()) return option.add(Argument::State, 2.0f * care_, "граната уже в руке");
        const float hit = blind ? n_.grenade_kill * n_.guess_share : grenade_chance(*target);
        option.add(Argument::Knowledge, hit * (n_.foe_worth + (blind ? 0.0f : care_ * closeness(*target))), blind ? "граната в окоп" : is_seen(*target) ? "враг близко" : "враг рядом, пулей не достать");
        const float steady = 0.5f * (me_.daring + me_.grasp);
        option.add(Argument::Character, hit * (tilt(steady) - 1.0f), steady > 0.5f ? "рука не дрогнет" : "не решается");
        // Без укрытия, которое спасает от осколков, бросать нельзя ближе их разлёта. Бугор, за которым укрыт только лёжа, не убежище.
        const bool shelter = here_ && (has(here_->gives, Protection::Trench) || (has(here_->gives, Protection::Parapet) && here_->stance != Stance::Prone));
        if (!shelter && flat_distance(place, self_.pose.position) < grenade_->fragments_m) option.add(Argument::Cover, -care_, "укрыться от осколков негде");
        weigh_friends(option, friend_near(place) ? 1.0f : 0.0f, unknown_near(target, place), 0.0f);
    }
    float throw_worth(const Contact& c) const {
        return grenade_chance(c) * n_.foe_worth - friend_worth_ * ((friend_near(c.last_position) ? 1.0f : 0.0f) + caution_ * unknown_near(&c, c.last_position));
    }
    float grenade_chance(const Contact& c) const {
        return n_.grenade_kill * unit(c.confidence) * (1.0f - unit(c.position_error_m / n_.grenade_error_m)) * (is_seen(c) ? n_.grenade_visible_share : 1.0f);
    }

    void bandage() {
        if (self_.loadout.bandages <= 0) return;
        float bleeding = 0.0f;
        for (const Wound& wound : state_.wounds) bleeding = std::max(bleeding, unit(wound.bleeding));
        if (bleeding <= 0.0f) return;
        Option& option = make(Job::Bandage, {ActionKind::BandageSelf, {}, incoming_ ? safest_stance() : self_.pose.stance});
        weigh_danger(option, n_.bandage_s, rate(option.action.stance, false, here_), resting_rate(), "здесь опасно");
        // Кровь не ждёт, но пока идёт бой, слабую терпит. На виду не начинает: сначала в укрытие.
        option.add(Argument::State, n_.bleed_worth * bleeding * (in_danger() ? bleeding : 1.0f), "идёт кровь");
        if (in_danger() && !is_covered() && !doing(ActionKind::BandageSelf)) option.add(Argument::Cover, -2.0f * care_, "сначала в укрытие");
        option.add(Argument::State, -n_.bleed_patience * state_.suppression, "прижат огнём");
        option.add(Argument::Character, in_danger() ? -(tilt(traits_.endurance) - 1.0f) * bleeding : 0.0f, "потерпит");
    }

    // Послан к раненому и дошёл: перевязывает, пока командир не скажет другого.
    void aid() {
        if (in_.order.kind != OrderKind::Rescue || !inside_order(self_.pose.position) || self_.loadout.bandages <= 0) return;
        const auto patient = std::ranges::find_if(in_.knowledge.contacts, [&](const Contact& c) {
            return is_friend(c) && c.condition == Condition::Incapacitated && inside_order(c.last_position);
        });
        // Сам ещё не разглядел, кто здесь лежит: верит приказу.
        const Vec3 lies = patient == in_.knowledge.contacts.end() ? in_.order.place : patient->last_position;
        Option& option = make(Job::Aid, {ActionKind::BandageOther, lies, self_.pose.stance});
        weigh_danger(option, n_.bandage_s, rate(option.action.stance, false, here_), resting_rate(), "здесь опасно");
        weigh_order(option, 1.0f, "приказано помочь");
        option.add(Argument::Character, n_.aid_care * tilt(traits_.care), "не бросит своего");
    }

    // --- Движение ---

    float moving_s(float metres, bool crawl) const {
        const float rise = self_.pose.stance == Stance::Prone && !crawl ? n_.rise_s : 0.0f;
        return metres * (crawl ? n_.crawl_slow : 1.0f) / n_.run_mps + rise;
    }

    // Уйти за metres и остаться там, где шанс выбыть there в секунду. Весь путь против всего времени, что он пролежит здесь.
    void weigh_move(Option& option, float metres, bool open, float there) const {
        const float seconds = moving_s(metres, option.action.stance == Stance::Prone);
        const float way = open || here_ ? 1.0f : n_.exposure_covered;  // по траншее идёт как в укрытии
        const float busy = way * rate(option.action.stance, false, open ? nullptr : here_);
        weigh_danger(option, seconds, busy, there, open ? "бежать по открытому опасно" : "двигаться опасно");
        if (open && pinned_ > 1.0f) option.add(Argument::State, -care_ * 0.5f * (pinned_ - 1.0f) * chance_within(busy, std::min(seconds, horizon_s())), "прижат огнём");
        option.add(Argument::State, -n_.tired_run * state_.fatigue / tilt(traits_.endurance), "нет сил");
        if (underfoot_ > 0.0f) option.add(Argument::Threat, -care_ * underfoot_, "под ногами мина");
        if (lit_ > 0.0f) option.add(Argument::Threat, -care_ * lit_, "светло, двигаться нельзя");
    }

    void take_cover() {
        if (!in_danger()) return;
        const bool from_cover = here_ && is_covered();
        for (const Stance gait : {Stance::Standing, Stance::Prone}) {
            std::optional<Option> best;
            for (const CoverSpot& spot : in_.covers) {
                if (spot.is_current || is_taken(spot.position) || (gait == Stance::Prone && spot.path_length_m > n_.crawl_max_m)) continue;
                // Из укрытия в соседнее: пригнувшись.
                Option option;
                option.action = {ActionKind::MoveTo, spot.position, gait == Stance::Standing && from_cover ? Stance::Crouching : gait};
                option.action.job = Job::TakeCover;
                weigh_move(option, spot.path_length_m, true, rate(std::max(spot.stance, Stance::Crouching), false, &spot));
                option.add(Argument::Cover, -n_.path_cost * spot.path_length_m, "далеко");
                option.add(Argument::Cover, spot.can_return_fire ? n_.fire_position : 0.0f, "оттуда можно отвечать");
                if (from_cover && here_->can_return_fire) option.add(Argument::Cover, -n_.fire_position, "и здесь укрыт");
                weigh_leaving(option);
                if (doing(ActionKind::MoveTo) && flat_distance(spot.position, in_.activity.action.target) < n_.same_place_m) option.add(Argument::Character, n_.resolve, "уже бежит туда");
                if (!best || option.score() > best->score()) best = option;
            }
            if (best) options_.push_back(*best);
        }
    }

    void obey() {
        if (!must_go()) return;
        const float metres = flat_distance(in_.order.place, self_.pose.position);
        Option& option = make(Job::Obey, {ActionKind::MoveTo, in_.order.place, in_danger() && !(in_.order.quietly && pinned_ <= 1.0f) ? Stance::Standing : Stance::Crouching});
        // Добежит и заляжет: в укрытии, если оно там есть.
        const auto spot = std::find_if(in_.covers.begin(), in_.covers.end(), [&](const CoverSpot& s) { return flat_distance(s.position, in_.order.place) < n_.same_place_m; });
        const bool covered = spot != in_.covers.end();
        weigh_move(option, metres, true, rate(covered ? std::max(spot->stance, Stance::Crouching) : Stance::Prone, false, covered ? &*spot : nullptr));
        weigh_order(option, 1.0f, "приказ");
    }

    // Насколько дальше от врага окажется. Врагов несколько: считает по тому, от кого ушёл меньше всего.
    float gain_m(Vec3 place) const {
        float least = gain_from(*worst_, place);
        for (const Threat& threat : in_.knowledge.threats) {
            if (can_answer(threat) && belief(threat) > n_.rival_share * belief(*worst_)) least = std::min(least, gain_from(threat, place));
        }
        return least;
    }

    float gain_from(const Threat& threat, Vec3 place) const {
        if (threat.source) return flat_distance(place, *threat.source) - flat_distance(self_.pose.position, *threat.source);
        const Vec3 step = place - self_.pose.position;
        return -(step.x * threat.direction.x + step.y * threat.direction.y);
    }

    // Уйти подальше от врага в знакомое место. Там опасность меньше, но место бросать стыдно, а своих жалко.
    void retreat() {
        if (!in_danger()) return;
        const FamiliarArea* best = nullptr;
        float most = n_.retreat_gain_m;
        for (const FamiliarArea& area : in_.knowledge.familiar) {
            if (flat_distance(area.center, self_.pose.position) > n_.retreat_max_m) continue;
            const float gain = gain_m(area.center);
            if (gain > most) best = &area, most = gain;
        }
        if (!best) return;
        // Вышел закрытой дорогой, по траншее: ею и идёт до конца.
        const bool on_way = doing(ActionKind::MoveTo) && in_.activity.action.job == Job::Retreat && in_.activity.action.stance == Stance::Crouching;
        const bool hidden = on_way || covered_from(*worst_, Stance::Crouching, here_);
        Option& option = make(Job::Retreat, {ActionKind::MoveTo, best->center, hidden && state_.fear_stage != FearStage::Apathetic ? Stance::Crouching : Stance::Standing});
        weigh_move(option, flat_distance(best->center, self_.pose.position), !hidden, resting_rate() * (1.0f - unit(most / n_.retreat_far_m)));
        option.add(Argument::State, care_ * state_.fear, "страшно оставаться");
        option.add(Argument::Cover, -n_.retreat_shame * tilt(me_.duty), "место бросать нельзя");
        option.add(Argument::Character, -n_.friends_stay * tilt(traits_.care) * friends_, "своих не бросит");
        weigh_leaving(option);
    }

    // --- Что меняет всё сразу ---

    // Враг в двух шагах убьёт, где ни лежи. Спасает то, что его выведет или уведёт отсюда. Испуганный об этом не думает.
    void weigh_close_enemy() {
        float near = 0.0f;
        for (const Contact& c : in_.knowledge.contacts) near = std::max(near, closeness(c));
        const float death = care_ * chance_within(n_.close_rate * near, n_.close_s) * (1.0f - state_.fear);
        if (death <= 0.0f) return;
        for (Option& option : options_) {
            float saved = 0.0f;
            switch (option.action.job) {
                case Job::Fight: saved = killed_; break;
                case Job::Grenade: saved = 0.5f * n_.grenade_kill; break;
                case Job::Watch: case Job::Search: saved = n_.spot_share; break;
                case Job::Reload: saved = self_.loadout.rounds_loaded <= 0 ? n_.spot_share : 0.0f; break;
                case Job::Retreat: case Job::TakeCover: case Job::Obey: {
                    saved = 0.5f * unit(flat_distance(option.action.target, self_.pose.position) / n_.rush_m);
                    break;
                }
                default: break;
            }
            option.add(Argument::Threat, -death * (1.0f - saved), "враг рядом, вот-вот ворвётся");
        }
    }

    // Третья ступень страха: замереть или бежать. Остальные доводы остаются, но их почти не слышно.
    void break_down() {
        if (state_.fear_stage != FearStage::Apathetic) return;
        for (Option& option : options_) {
            if (option.action.job == Job::Shelter) option.add(Argument::State, n_.freeze, "оцепенел от страха");
            else if (option.action.job == Job::Retreat) option.add(Argument::State, n_.freeze * tilt(traits_.initiative) / tilt(traits_.discipline) - 0.5f, "паника, бежит");
            else option.add(Argument::State, -n_.freeze, "сорвался от страха");
        }
    }

    bool matches(const Option& option) const {
        const Action &a = option.action, &b = in_.activity.action;
        if (!running_ || a.kind != b.kind) return false;
        switch (a.kind) {
            case ActionKind::MoveTo: return flat_distance(a.target, b.target) < n_.same_place_m && (a.stance == Stance::Prone) == (b.stance == Stance::Prone);
            case ActionKind::ChangeStance: return a.stance == b.stance;
            case ActionKind::Peek: return flat_distance(a.target, b.target) < n_.look_turn_m;
            case ActionKind::Shoot: {  // место того же врага уточнилось: целится в него же
                const Contact* foe = contact_at(a.target);
                return aside_m(a.target) < n_.same_target_m + (foe ? foe->position_error_m : 0.0f);
            }
            case ActionKind::ThrowGrenade: return flat_distance(a.target, b.target) < n_.same_target_m;
            default: return true;
        }
    }
    const Option* current() const {
        const auto found = std::find_if(options_.begin(), options_.end(), [&](const Option& o) { return matches(o); });
        return found == options_.end() ? nullptr : &*found;
    }

    bool foe_appeared_close() const {
        return std::any_of(in_.knowledge.contacts.begin(), in_.knowledge.contacts.end(), [&](const Contact& c) { return is_seen(c) && closeness(c) > 0.5f; });
    }

    // Поднимается или целится слишком долго: что-то мешает, дальше лежать и стараться незачем.
    bool is_stuck() const {
        const ActionKind kind = in_.activity.action.kind;
        const bool fired = kind == ActionKind::Shoot && in_.since_shot_s && *in_.since_shot_s <= in_.activity.elapsed_s;
        return running_ && (is_raised(kind) || kind == ActionKind::ChangeStance) && !fired && in_.activity.elapsed_s > n_.stuck_s && in_.activity.grenade == GrenadeIn::Pouch;
    }

    // Случилось ли важное, ради чего бросают начатое. Мелкие перемены опасности сюда не входят, поэтому боец не мечется.
    bool interrupted() const {
        const Action& now = in_.activity.action;
        if (state_.fear_stage == FearStage::Apathetic || is_stuck()) return true;
        switch (now.kind) {
            case ActionKind::Wait: return true;  // ждать можно вечно, поэтому решает каждый раз
            case ActionKind::ChangeStance: return false;
            case ActionKind::ThrowGrenade: return !is_throwing();
            case ActionKind::Peek: return sees_foe() || (gun_ && self_.loadout.rounds_loaded <= 0) || just_fired_at_ || incoming_ || (now.job == Job::Watch && is_searching());
            case ActionKind::Shoot: {
                const bool fired = in_.since_shot_s && *in_.since_shot_s <= in_.activity.elapsed_s;
                return incoming_ || friend_in_line(now.target) + unknown_in_line(contact_at(now.target), now.target) > 0.5f || (!fired && state_.suppression > n_.pinned_from && just_fired_at_ && !foe_appeared_close());
            }
            case ActionKind::MoveTo: {
                const bool told_else = now.job == Job::Obey && flat_distance(now.target, in_.order.place) > n_.same_place_m;
                if (now.stance != Stance::Standing) return true;
                // Рывок: добегает. Длиннее dash_s под огнём не бегут.
                return told_else || incoming_ || (in_danger() && in_.activity.elapsed_s > n_.dash_s && now.job == Job::Obey);
            }
            case ActionKind::Reload:
            case ActionKind::BandageOther: return incoming_ || (foe_appeared_close() && self_.loadout.rounds_loaded > 0);
            case ActionKind::BandageSelf: return incoming_ || (in_danger() && !is_covered()) || (foe_appeared_close() && self_.loadout.rounds_loaded > 0);
        }
        return true;
    }

    // Начатый шаг доводит до конца, даже если сейчас другое кажется чуть лучше.
    const Option& stand_by(const Option& busy) {
        float best = busy.score();
        for (const Option& option : options_) best = std::max(best, option.score());
        Option& kept = options_[static_cast<std::size_t>(&busy - options_.data())];
        kept.add(Argument::Character, best - kept.score(), resolve_note);
        return kept;
    }

    // Чем занят, тем и занимается, пока другое не станет заметно лучше. Дисциплинированный упорнее.
    void keep_resolve() {
        const Job job = in_.activity.action.job;
        for (Option& option : options_) {
            const bool same = option.action.job == job || (job == Job::Watch && option.action.job == Job::Search) || (job == Job::Search && option.action.job == Job::Watch);
            if (same && job != Job::None) option.add(Argument::Character, n_.resolve * tilt(me_.duty), resolve_note);
        }
    }

    // Только что не получилось: сразу то же самое не повторяет.
    void learn_from_failure() {
        if (in_.activity.phase != ActionPhase::Failed && !is_stuck()) return;
        for (Option& option : options_) {
            const ActionKind kind = option.action.kind;
            if (kind == in_.activity.action.kind && kind != ActionKind::Wait && kind != ActionKind::ChangeStance) option.add(Argument::Knowledge, -n_.failed, "только что не вышло");
        }
    }

    void act_on_impulse() {
        Random random = in_.random;
        const float size = n_.impulse / tilt(me_.grasp);
        for (Option& option : options_) option.add(Argument::State, random.between(-size, size), impulse_note);
    }

    Decision answer(const Option& chosen, bool keep) const {
        std::vector<const Option*> order;  // по одному варианту на дело, лучшие первыми
        for (const Option& option : options_) {
            if (&option != &chosen) order.push_back(&option);
        }
        std::stable_sort(order.begin(), order.end(), [](const Option* a, const Option* b) { return a->score() > b->score(); });
        // Почему прячется, понятнее всего в сравнении с тем, чтобы подняться.
        const auto other = std::find_if(order.begin(), order.end(), [&](const Option* o) {
            return o->action.job != chosen.action.job && (chosen.action.job != Job::Shelter || is_raised(o->action.kind));
        });
        Decision decision;
        // Перевязку продолжает, но ложится: это уже другое поручение телу, сделанное при этом не пропадает.
        const bool lower = chosen.action.kind == ActionKind::BandageSelf && chosen.action.stance > std::max(self_.pose.stance, in_.activity.action.stance);
        decision.keep_current = keep && !lower;
        decision.action = decision.keep_current ? in_.activity.action : chosen.action;
        decision.score = chosen.score();
        const char* why = other == order.end() ? "" : advantage(chosen, **other);
        if (keep && why == impulse_note) why = resolve_note;
        decision.reason = {text(phrases(chosen.action).chosen, why), chosen.arguments()};
        for (const Option* option : order) {
            const bool told = option->action.job == chosen.action.job || std::any_of(decision.rejected.begin(), decision.rejected.end(), [&](const RejectedOption& r) { return r.action.job == option->action.job; });
            if (told || decision.rejected.size() >= n_.rejected_max) continue;
            decision.rejected.push_back({option->action, option->score(), {text(phrases(option->action).rejected, advantage(chosen, *option)), option->arguments()}});
        }
        return decision;
    }

    static std::string text(const char* what, const char* why) { return std::string(what) + ": " + why; }

    const Numbers& n_;
    const std::vector<WeaponNumbers>& weapons_;
    const DecisionInput& in_;
    const Body& self_;
    const Character& traits_;
    const FighterState& state_;
    Outlook me_;

    bool running_ = false;
    const CoverSpot* here_ = nullptr;  // укрытие под ним, даже если сейчас он из него поднялся
    const Threat* worst_ = nullptr;
    float underfoot_ = 0.0f;
    float lit_ = 0.0f;
    bool incoming_ = false;
    float burst_in_s_ = std::numeric_limits<float>::max();
    bool just_fired_at_ = false;
    float friends_ = 0.0f;  // насколько уверен, что свои рядом
    float care_ = 1.0f;     // во сколько ценит свою жизнь против средней
    float pinned_ = 1.0f;   // во сколько раз опаснее кажется подняться
    float friend_worth_ = 0.0f, caution_ = 1.0f;
    float order_ = 0.0f, trust_ = 0.0f, risk_limit_ = 0.0f;
    float killed_ = 0.0f;  // шанс вывести врага, если стрелять
    const WeaponNumbers* gun_ = nullptr;
    const WeaponNumbers* grenade_ = nullptr;
    float thrift_ = 0.0f;  // 0: патронов хватает, 1: последние
    std::vector<Option> options_;
};

class DecisionMaker final : public DecisionPart {
public:
    DecisionMaker(const Catalog& catalog, const ParameterTable& numbers) : numbers_(numbers) {
        for (const WeaponType& weapon : catalog.weapons) weapons_.push_back(weapon_numbers(weapon));
    }
    Decision decide(const DecisionInput& input) const override { return Mindset(numbers_, weapons_, input).decide(); }

private:
    Numbers numbers_;
    std::vector<WeaponNumbers> weapons_;
};

}  // namespace

std::unique_ptr<DecisionPart> make_decision(const Catalog& catalog, const ParameterTable& numbers) {
    return std::make_unique<DecisionMaker>(catalog, numbers);
}

}  // namespace callsign
