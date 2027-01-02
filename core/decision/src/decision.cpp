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
float lean(float trait) { return 2.0f * unit(trait) - 1.0f; }

float flat_distance(Vec3 a, Vec3 b) { return std::hypot(a.x - b.x, a.y - b.y); }

struct Numbers {
    float threat_weight, threat_composure, threat_fear, threat_crowd;
    float exposure_crouching, exposure_prone, exposure_raised, exposure_covered, glance_share, comfort;
    float run_full_m, crawl_slow, crawl_max_m, incoming_weight;
    float suppression_weight, fresh_weight, fresh_s, suppression_move, fear_weight, fatigue_move, fatigue_endurance;
    float impulse, impulse_rare, impulse_strong, impulse_fatigue, nerve_patience, nerve_weight, freeze_weight, panic_run, panic_run_from;
    float look_weight, patience_s, patience_composure, patience_experience, patience_order, patience_max;
    float look_order, look_observation;
    float shoot_weight, answer_weight, guess_share, seen_s, up_weight, shoot_initiative, shoot_discipline;
    float friends_weight, pause_s, pause_weight;
    float thrift_magazines, thrift_discipline, thrift_composure, thrift_pause, thrift_patience, thrift_weight;
    float reload_empty, reload_low, reload_low_share;
    float grenade_weight, grenade_visible_share, grenade_error_m, grenade_friend_m, line_friend_m, line_beyond_m, sure_hit_m, grenade_nerve, grenade_margin_s;
    float forbid_weight, fire_position, unsafe_weight, near_cover_m, dash_s, dash_rest_s, dash_weight;
    float retreat_weight, retreat_experience, retreat_fear_from, retreat_threat, retreat_cost, retreat_initiative;
    float retreat_gain_m, retreat_close_m, retreat_max_m, no_ammo_retreat;
    float order_weight, order_discipline, order_fear, order_trust, risk_spare, risk_any_cost;
    float bandage_weight, bandage_base, bandage_later, bandage_quiet, bandage_endurance;
    float commit_weight, commit_discipline, commit_first, commit_first_s, failed_weight;
    float same_place_m, taken_m, same_target_m, danger_from, fresh_from, look_ahead_m, look_turn_m, blind_share, thrift_start;
    float suppression_busy, busy_covered, bandage_started, effort_start, effort_crawl, effort_covered, path_cost, path_keep;
    float head_known_from, rush_weight, rush_m, cover_bonus, rival_share, friends_stay, friend_known_from, friend_error_m;
    float unknown_weight, unknown_discipline, unknown_experience, unknown_own, unknown_near, unknown_near_m, unknown_fired, fired_at_me_s;
    float identify_weight, empty_m, horizon_s, horizon_experience, horizon_fear, run_mps, rise_s, search_s, search_step, search_look_s, cover_burst, cover_calm_s, cover_near_m, task_m;
    std::size_t rejected_max;

    explicit Numbers(const ParameterTable& table) {
        const auto read = [&](const char* name, float& into, float min, float max) {
            into = static_cast<float>(table.at(name).value);
            if (!(into >= min && into <= max)) throw std::invalid_argument(std::string("решение: не подходит ") + name);
        };
        const auto part = [&](const char* name, float& into) { read(name, into, 0.0f, 1.0f); };
        const auto weight = [&](const char* name, float& into) { read(name, into, 0.0f, 20.0f); };
        const auto spread = [&](const char* name, float& into) { read(name, into, 1.0f, 10.0f); };
        const auto size = [&](const char* name, float& into) { read(name, into, 0.05f, 1e4f); };  // секунды и метры: на них делим

        weight("threat_weight", threat_weight);
        spread("threat_composure", threat_composure);
        weight("threat_fear", threat_fear);
        part("threat_crowd", threat_crowd);
        part("exposure_crouching", exposure_crouching);
        part("exposure_prone", exposure_prone);
        part("exposure_raised", exposure_raised);
        part("exposure_covered", exposure_covered);
        part("glance_share", glance_share);
        part("comfort", comfort);
        size("run_full_m", run_full_m);
        spread("crawl_slow", crawl_slow);
        size("crawl_max_m", crawl_max_m);
        weight("incoming_weight", incoming_weight);

        weight("suppression_weight", suppression_weight);
        weight("rush_weight", rush_weight);
        size("rush_m", rush_m);
        size("head_known_from", head_known_from);
        weight("fresh_weight", fresh_weight);
        size("fresh_s", fresh_s);
        weight("suppression_move", suppression_move);
        weight("fear_weight", fear_weight);
        weight("fatigue_move", fatigue_move);
        spread("fatigue_endurance", fatigue_endurance);
        part("impulse", impulse);
        part("impulse_rare", impulse_rare);
        weight("impulse_strong", impulse_strong);
        weight("impulse_fatigue", impulse_fatigue);
        spread("nerve_patience", nerve_patience);
        weight("nerve_weight", nerve_weight);
        weight("freeze_weight", freeze_weight);
        weight("panic_run", panic_run);
        weight("panic_run_from", panic_run_from);

        weight("look_weight", look_weight);
        size("patience_s", patience_s);
        spread("patience_composure", patience_composure);
        spread("patience_experience", patience_experience);
        read("patience_order", patience_order, 0.05f, 1.0f);
        spread("patience_max", patience_max);
        weight("look_order", look_order);
        weight("look_observation", look_observation);

        weight("shoot_weight", shoot_weight);
        weight("answer_weight", answer_weight);
        part("guess_share", guess_share);
        size("seen_s", seen_s);
        weight("up_weight", up_weight);
        weight("shoot_initiative", shoot_initiative);
        weight("shoot_discipline", shoot_discipline);
        weight("friends_weight", friends_weight);
        size("pause_s", pause_s);
        weight("pause_weight", pause_weight);

        size("thrift_magazines", thrift_magazines);
        spread("thrift_discipline", thrift_discipline);
        spread("thrift_composure", thrift_composure);
        weight("thrift_pause", thrift_pause);
        weight("thrift_patience", thrift_patience);
        weight("thrift_weight", thrift_weight);
        weight("reload_empty", reload_empty);
        weight("reload_low", reload_low);
        part("reload_low_share", reload_low_share);

        weight("grenade_weight", grenade_weight);
        part("grenade_visible_share", grenade_visible_share);
        size("grenade_error_m", grenade_error_m);
        size("grenade_friend_m", grenade_friend_m);
        size("line_friend_m", line_friend_m);
        size("sure_hit_m", sure_hit_m);
        size("line_beyond_m", line_beyond_m);
        weight("grenade_nerve", grenade_nerve);
        size("grenade_margin_s", grenade_margin_s);
        weight("forbid_weight", forbid_weight);

        weight("fire_position", fire_position);
        weight("unsafe_weight", unsafe_weight);
        size("near_cover_m", near_cover_m);
        size("dash_s", dash_s);
        size("dash_rest_s", dash_rest_s);
        weight("dash_weight", dash_weight);
        weight("retreat_weight", retreat_weight);
        spread("retreat_experience", retreat_experience);
        read("retreat_fear_from", retreat_fear_from, 0.0f, 0.95f);
        weight("retreat_threat", retreat_threat);
        weight("retreat_cost", retreat_cost);
        weight("retreat_initiative", retreat_initiative);
        size("retreat_gain_m", retreat_gain_m);
        size("retreat_close_m", retreat_close_m);
        size("retreat_max_m", retreat_max_m);
        weight("no_ammo_retreat", no_ammo_retreat);

        weight("order_weight", order_weight);
        spread("order_discipline", order_discipline);
        part("order_fear", order_fear);
        read("order_trust", order_trust, 0.0f, 2.0f);
        part("risk_spare", risk_spare);
        part("risk_any_cost", risk_any_cost);

        weight("bandage_weight", bandage_weight);
        weight("bandage_base", bandage_base);
        weight("bandage_later", bandage_later);
        weight("bandage_endurance", bandage_endurance);

        weight("commit_weight", commit_weight);
        spread("commit_discipline", commit_discipline);
        weight("commit_first", commit_first);
        size("commit_first_s", commit_first_s);
        weight("failed_weight", failed_weight);

        size("same_place_m", same_place_m);
        size("taken_m", taken_m);
        size("same_target_m", same_target_m);
        size("look_ahead_m", look_ahead_m);
        size("look_turn_m", look_turn_m);
        size("friend_error_m", friend_error_m);
        weight("unknown_weight", unknown_weight);
        size("unknown_discipline", unknown_discipline);
        size("unknown_experience", unknown_experience);
        part("unknown_own", unknown_own);
        part("unknown_near", unknown_near);
        size("unknown_near_m", unknown_near_m);
        part("unknown_fired", unknown_fired);
        size("fired_at_me_s", fired_at_me_s);
        weight("identify_weight", identify_weight);
        size("empty_m", empty_m);
        size("horizon_s", horizon_s);
        spread("horizon_experience", horizon_experience);
        read("horizon_fear", horizon_fear, 0.0f, 0.95f);
        size("run_mps", run_mps);
        size("rise_s", rise_s);
        size("search_s", search_s);
        size("search_step_deg", search_step);
        search_step *= 3.14159265f / 180.0f;
        size("search_look_s", search_look_s);
        read("cover_burst", cover_burst, 1.0f, 50.0f);
        size("cover_calm_s", cover_calm_s);
        size("cover_near_m", cover_near_m);
        size("task_m", task_m);
        part("danger_from", danger_from);
        part("blind_share", blind_share);
        part("thrift_start", thrift_start);
        part("busy_covered", busy_covered);
        part("bandage_started", bandage_started);
        part("bandage_quiet", bandage_quiet);
        part("effort_start", effort_start);
        part("effort_crawl", effort_crawl);
        part("effort_covered", effort_covered);
        part("path_cost", path_cost);
        part("path_keep", path_keep);
        part("cover_bonus", cover_bonus);
        part("rival_share", rival_share);
        part("friend_known_from", friend_known_from);
        weight("suppression_busy", suppression_busy);
        weight("friends_stay", friends_stay);
        read("fresh_from", fresh_from, 0.0f, 0.99f);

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

enum class Intent : std::uint8_t { Hide, Look, Shoot, CoverFire, Reload, Grenade, Bandage, TakeCover, FollowOrder, Retreat, GoOn };

struct Phrases {
    const char* chosen;
    const char* rejected;
};

Phrases phrases(Intent intent, const Action& action) {
    switch (intent) {
        case Intent::Hide:
            if (action.kind == ActionKind::Wait) return {"Не высовываюсь", "Не остаюсь внизу"};
            return action.stance == Stance::Prone ? Phrases{"Ложусь", "Не ложусь"} : Phrases{"Пригибаюсь", "Не пригибаюсь"};
        case Intent::Look: return {"Смотрю", "Не выглядываю"};
        case Intent::Shoot: return {"Стреляю", "Не стреляю"};
        case Intent::CoverFire: return {"Прикрываю огнём", "Не прикрываю огнём"};
        case Intent::Reload: return {"Перезаряжаюсь", "Не перезаряжаюсь"};
        case Intent::Grenade: return {"Бросаю гранату", "Не бросаю гранату"};
        case Intent::Bandage: return {"Перевязываюсь", "Не перевязываюсь"};
        case Intent::TakeCover:
            return action.stance == Stance::Prone ? Phrases{"Ползу в укрытие", "Не ползу в укрытие"}
                                                  : Phrases{"Бегу в укрытие", "Не бегу в укрытие"};
        case Intent::FollowOrder: return {"Иду, куда приказано", "Не иду, куда приказано"};
        case Intent::Retreat: return {"Отхожу", "Не отхожу"};
        case Intent::GoOn: return {"Двигаюсь дальше", "Не двигаюсь дальше"};
    }
    return {"", ""};
}

constexpr std::size_t argument_count = static_cast<std::size_t>(Argument::Cover) + 1;

// Одна запись в счёте поступка.
struct Entry {
    Argument argument = Argument::Threat;
    float value = 0.0f;
    const char* note = "";  // увидит игрок
    // Инерция: начатое дело, пауза между очередями. Причиной называется, только если без неё выбор был бы другим.
    bool inertia = false;
};

constexpr const char* impulse_note = "поддался порыву";

struct Option {
    Intent intent = Intent::Hide;
    Action action;
    bool current = false;  // это уже начатое дело
    bool started = false;  // цель та же, по которой он уже начал
    float doubt = 0.0f;  // 0..1: на линии или у места броска неопознанный, и насколько он похож на своего
    std::array<float, argument_count> sums{};
    std::vector<Entry> entries;

    void add(Argument argument, float value, const char* note, bool inertia = false) {
        sums[static_cast<std::size_t>(argument)] += value;
        entries.push_back({argument, value, note, inertia});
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

// Чем better лучше, чем worse. Называет то, что и правда решило: довод, который в сумме за этот выбор,
// и самую весомую его часть. Решил случайный порыв: так и говорит.
const char* advantage(const Option& better, const Option& worse) {
    std::vector<Entry> gains;  // одинаковые слова у обоих вариантов это одна запись: насколько better выигрывает на ней
    const auto count = [&](const Option& option, float sign) {
        for (const Entry& e : option.entries) {
            const auto same = std::find_if(gains.begin(), gains.end(), [&](const Entry& g) {
                return g.argument == e.argument && std::string_view(g.note) == e.note;
            });
            if (same == gains.end()) gains.push_back({e.argument, sign * e.value, e.note, e.inertia});
            else same->value += sign * e.value;
        }
    };
    count(better, 1.0f);
    count(worse, -1.0f);

    float total = 0.0f, impulse = 0.0f, inertia = 0.0f;
    for (const Entry& g : gains) {
        total += g.value;
        if (g.note == impulse_note) impulse += g.value;
        else if (g.inertia) inertia += g.value;
    }
    if (total - impulse <= 0.0f) return impulse_note;
    const bool without_inertia = total - impulse - inertia > 0.0f;
    const char* note = nullptr;
    float most = 0.0f;
    for (const Entry& g : gains) {
        const auto i = static_cast<std::size_t>(g.argument);
        if (g.note == impulse_note || (g.inertia && without_inertia) || better.sums[i] <= worse.sums[i]) continue;
        if (g.value > most) most = g.value, note = g.note;
    }
    return note ? note : impulse_note;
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
class Mindset {
public:
    Mindset(const Numbers& numbers, const std::vector<WeaponNumbers>& weapons, const DecisionInput& input)
        : n_(numbers), weapons_(weapons), in_(input), self_(input.self), traits_(input.character), state_(input.state) {
        running_ = in_.activity.phase == ActionPhase::Running;
        for (const CoverSpot& spot : in_.covers) {
            if (spot.is_current) here_ = &spot;
        }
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
            if (can_answer(threat)) answerable_ = std::max(answerable_, b);
            if (threat.can_respond == CanRespond::No && threat.time_to_react_s) {
                incoming_ = true;
                burst_in_s_ = std::min(burst_in_s_, std::max(*threat.time_to_react_s, 0.1f));
            }
        }
        for (const Contact& c : in_.knowledge.contacts) {
            if (is_friend(c) && !out_of_action(c)) friends_ = std::max(friends_, unit(c.confidence));
            // Выстрел оттуда, откуда грозит опасность, слышал только что.
            if (!c.subject && !is_friend(c) && worst_ && worst_->source && *worst_->source == c.last_position) {
                just_fired_at_ = just_fired_at_ || age_s(c) <= n_.fresh_s;
            }
        }
        care_ = n_.threat_weight * factor(traits_.composure, 1.0f / n_.threat_composure) * (1.0f + n_.threat_fear * state_.fear);
        if (in_.order.kind != OrderKind::None) {
            order_ = n_.order_weight * factor(traits_.discipline, n_.order_discipline) * (1.0f - n_.order_fear * state_.fear);
            trust_ = order_ * n_.order_trust * (unit(state_.trust_in_commander) - 0.5f);
            if (in_.order.risk == RiskLimit::SparePeople) risk_limit_ = n_.risk_spare;
            if (in_.order.risk == RiskLimit::AtAnyCost) risk_limit_ = -n_.risk_any_cost;
        }
        if (self_.loadout.weapon.value < weapons_.size() && weapons_[self_.loadout.weapon.value].kind == WeaponKind::SmallArm) {
            gun_ = &weapons_[self_.loadout.weapon.value];
            const float from = n_.thrift_magazines * static_cast<float>(gun_->magazine) *
                               factor(traits_.discipline, n_.thrift_discipline) * factor(traits_.composure, n_.thrift_composure);
            const auto rounds = static_cast<float>(self_.loadout.rounds_loaded + self_.loadout.rounds_spare);
            if (rounds < from) thrift_ = 1.0f - (1.0f - n_.thrift_start) * rounds / from;  // порог виден сразу, дальше плавно до 1
        }
        if (self_.loadout.grenade.value < weapons_.size() && weapons_[self_.loadout.grenade.value].kind == WeaponKind::Grenade) {
            grenade_ = &weapons_[self_.loadout.grenade.value];
        }
    }

    Decision decide() {
        hide();
        look();
        // Прикрывая, обычным огнём бьёт только по тому, кого видит: наугад стреляет реже и туда, куда велено.
        if (!cover_by_fire() || sees_foe()) shoot();
        reload();
        throw_grenade();
        bandage();
        take_cover();
        follow_order();
        retreat();
        go_on();
        commit();
        learn_from_failure();
        break_down();
        act_on_impulse();
        return choose();
    }

private:
    // Свой это с той же стороны, что и он сам. Не понял, чей: ни свой, ни чужой.
    bool is_friend(const Contact& c) const { return c.side && *c.side == self_.side; }
    bool is_foe(const Contact& c) const { return c.side && *c.side != self_.side; }

    // --- Опасность ---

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

    void weigh_risk(Option& option, float amount, const char* note) const {
        option.add(Argument::Threat, -care_ * amount, note);
        if (risk_limit_ != 0.0f) {
            option.add(Argument::RiskLimit, -care_ * amount * risk_limit_, risk_limit_ > 0.0f ? "велено беречь людей" : "велено любой ценой");
        }
    }

    // Подняться над укрытием: общее для «выглянуть», «стрелять» и «бросить».
    void weigh_rising(Option& option) const {
        // Высовывается ненадолго, остальное время прячется тут же: на открытом месте его достанут и тогда.
        // Ниже, чем сейчас, действие его не опустит: кто стоит, тот стоя и стреляет. Меньшая поза выше.
        const float up = risk(std::min(option.action.stance, self_.pose.stance), true, here_);
        const float down = std::min({risk(Stance::Prone, false, here_), risk(Stance::Crouching, false, here_), risk(Stance::Standing, false, here_)});
        weigh_risk(option, down + (up - down) * n_.glance_share, "высунуться опасно");
        // Из-за укрытия показывает только голову и тут же прячется: пули прижимают его слабее во столько же раз, во сколько там безопаснее.
        // Это знает опытный, а новичок под пулями об этом не думает. Бросая гранату, показывается дольше и не только головой.
        const bool head_only = here_ && is_covered() && option.intent != Intent::Grenade;
        const float knows = head_only ? unit(state_.experience / n_.head_known_from) : 0.0f;
        option.add(Argument::State, -n_.suppression_weight * state_.suppression * (1.0f - knows * (1.0f - n_.exposure_raised * n_.glance_share)), "прижат огнём");
        option.add(Argument::State, -n_.fresh_weight * (just_fired_at_ ? 1.0f : unit((state_.suppression - n_.fresh_from) / (1.0f - n_.fresh_from))), "пуля только что прошла рядом");
        if (incoming_) option.add(Argument::Threat, -n_.incoming_weight, "летит мина");
        // Испуганный думает не об этом, а как уцелеть сейчас.
        option.add(Argument::Threat, n_.rush_weight * rush() * (1.0f - state_.fear), "враг рядом, вот-вот ворвётся");
    }

    // 0..1: насколько близко враг, который может дойти до него, пока он лежит и не смотрит. Укрытие от такого не спасёт.
    float rush() const {
        float most = 0.0f;
        for (const Contact& c : in_.knowledge.contacts) {
            if (!is_foe(c) || out_of_action(c)) continue;
            most = std::max(most, unit(c.confidence) * unit(1.0f - flat_distance(c.last_position, self_.pose.position) / n_.rush_m));
        }
        return most;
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

    // --- Время ---

    bool doing(ActionKind kind) const { return running_ && in_.activity.action.kind == kind; }

    // Сколько уже сидит внизу и ничего не делает.
    float waited_s() const { return doing(ActionKind::Wait) ? in_.activity.elapsed_s : 0.0f; }

    // Сколько шагов длится начатое. elapsed_s копится сложением и за минуты уходит от настоящего времени,
    // поэтому повторяет то же сложение.
    Tick running_ticks() const {
        Tick ticks = 0;
        const float dt = in_.clock.dt();
        for (float sum = 0.0f; sum + 0.5f * dt < in_.activity.elapsed_s; sum += dt) ++ticks;
        return ticks;
    }

    // Насколько он собран в этот раз, от -1 до 1. Выпадает один раз на каждое «залёг и жду» и держится, пока ждёт.
    float nerve() const {
        if (!doing(ActionKind::Wait)) return 0.0f;
const Tick since = in_.clock.tick - running_ticks();
        Random steady = in_.steady;
        const std::uint64_t seed = (static_cast<std::uint64_t>(steady.next()) << 32u) | steady.next();
        Random episode(seed, static_cast<std::uint64_t>(since));
        return episode.between(-1.0f, 1.0f);
    }

    // Бросил гранату и ждёт взрыва. Если перед этим ложился, точка броска перешла из того действия.
    bool awaits_burst() const {
        const ActionKind kind = in_.activity.action.kind;
        return (doing(ActionKind::Wait) || kind == ActionKind::ChangeStance) && in_.activity.action.target != Vec3{};
    }

    // --- Варианты ---

    Option& make(Intent intent, Action action) {
        Option option;
        option.intent = intent;
        option.action = action;
        options_.push_back(option);
        return options_.back();
    }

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

    void hide() {
        Stance best = safest_stance();
        const float least = risk(best, false, here_);
        // Граната уже улетела: дело ещё идёт, но осталось только спрятаться.
        const bool thrown = in_.activity.action.kind == ActionKind::ThrowGrenade &&
                            (in_.activity.phase == ActionPhase::Done || (running_ && in_.activity.grenade == GrenadeIn::Air));
        // Ждёт взрыва: не возится, пока укрыт и так.
        if ((thrown || awaits_burst()) && !self_.pose.exposed && is_covered()) best = self_.pose.stance;
        const bool settled = best == self_.pose.stance && !self_.pose.exposed;
        Action action{settled ? ActionKind::Wait : ActionKind::ChangeStance, {}, best};
        const float fuze = grenade_ ? grenade_->fuze_s + n_.grenade_margin_s : 0.0f;
        const bool burst_ahead = thrown || (awaits_burst() && waited_s() < fuze);
        if (burst_ahead) action.target = in_.activity.action.target;
        Option& option = make(Intent::Hide, action);
        weigh_risk(option, least, is_covered() ? "и здесь достанут" : "укрыться тут негде");
        weigh_answering(option, here_);
        if (burst_ahead) option.add(Argument::Threat, n_.forbid_weight, "сейчас рванёт граната");
    }

    // Из одного укрытия можно отвечать, в другом только лежать.
    void weigh_answering(Option& option, const CoverSpot* spot) const {
        if (spot && answerable_ > 0.0f) {
            option.add(Argument::Cover, spot->can_return_fire ? n_.fire_position : -n_.fire_position,
                       spot->can_return_fire ? "отсюда можно отвечать" : "отсюда не ответить");
        }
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

    void look() {
        Option& option = make(Intent::Look, {ActionKind::Peek, where_to_look(), rising_stance()});
        weigh_rising(option);
        option.add(Argument::State, -n_.fear_weight * state_.fear, "страшно");

        const bool has_job = must_watch();
        const float patience = n_.patience_s * factor(traits_.composure, 1.0f / n_.patience_composure) *
                               factor(state_.experience, 1.0f / n_.patience_experience) * (has_job ? n_.patience_order : 1.0f) *
                               (1.0f + n_.thrift_patience * thrift_) * std::pow(n_.nerve_patience, -nerve());
        float urge = std::min(waited_s() / patience, n_.patience_max);
        // Сколько смотреть, решает часть «действия». Кому приказано наблюдать, тот смотрит снова и снова.
        const bool just_looked = in_.activity.action.kind == ActionKind::Peek && in_.activity.phase == ActionPhase::Done;
        // После очереди не прячется сразу, если ничто не гонит вниз: смотрит, попал ли.
        const bool just_shot = in_.activity.action.kind == ActionKind::Shoot && in_.activity.phase == ActionPhase::Done && self_.pose.exposed;
        if (doing(ActionKind::Peek) || just_shot || (just_looked && in_.order.kind == OrderKind::Cover)) urge = 1.0f;
        const bool searching = is_searching();
        if (searching) urge = std::max(urge, 1.0f);
        if (just_fired_at_) urge = 0.0f;  // сколько бы ни ждал, тишины ещё нет
        option.add(Argument::Knowledge, n_.look_weight * urge, searching ? "там его уже нет, ищу" : "надо понять, что там");
        option.add(Argument::State, n_.nerve_weight * nerve(), nerve() > 0.0f ? "собрался с духом" : "не по себе");
        option.add(Argument::Character, n_.look_observation * lean(traits_.observation) * std::min(urge, 1.0f),
                   traits_.observation > 0.5f ? "привык всё замечать" : "наблюдать не привык");
        // Кто-то есть, а чей, непонятно: сначала опознать. Кто стреляет по нему самому, того опознавать уже незачем.
        const Contact* who = worst_ && worst_->source ? contact_at(*worst_->source) : nullptr;
        if (who && !who->side && !just_fired_at_) option.add(Argument::Knowledge, n_.identify_weight * may_be_own(*who), "сначала понять, кто там");
        if (has_job) option.add(Argument::Order, n_.look_order * std::min(urge, 1.0f), "приказано смотреть");
        // Ничего не ждёт и ничего не знает: смотреть незачем.
        if (!worst_ && in_.knowledge.contacts.empty() && !has_job) option.add(Argument::Knowledge, -n_.look_weight, "вокруг тихо");
    }

    float age_s(const Contact& c) const { return static_cast<float>(in_.clock.tick - c.last_noticed) * in_.clock.dt(); }

    // Кого только слышал, того не видит, как бы недавно это ни было.
    bool is_seen(const Contact& c) const { return c.subject && age_s(c) <= n_.seen_s; }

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
        return chance;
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
    bool friend_probably_in_line(Vec3 target) const { return friend_in_line(target) > 0.5f; }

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

    // Дисциплинированный и опытный без опознания не стреляет, остальные торопятся.
    float caution() const {
        return n_.unknown_weight * factor(traits_.discipline, n_.unknown_discipline) * factor(state_.experience, n_.unknown_experience);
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

    // Лучшая цель из тех, где своих не заденет, и лучше та, где нет сомнений, кого заденет.
    // Нет такой: лучшая из остальных, чтобы было что отвергнуть.
    struct Target {
        const Contact* contact = nullptr;
        float worth = 0.0f;
        float doubt = 0.0f;  // 0..1: насколько похоже, что заденет своего
        bool safe = false;
        bool started = false;  // это тот, по кому он уже начал
    };
    template <class Worth, class Endangers, class Doubt>
    Target best_target(ActionKind kind, float weight, Worth worth_of, Endangers endangers, Doubt doubt_of) const {
        Target best, started;
        const auto value = [&](const Target& t) { return weight * t.worth - caution() * t.doubt; };
        float nearest = std::numeric_limits<float>::max();
        for (const Contact& c : in_.knowledge.contacts) {
            if (!is_foe(c) || out_of_action(c) || not_there(c)) continue;
            const float worth = worth_of(c);
            if (worth <= 0.0f) continue;
            const bool safe = !endangers(c);
            const Target each{&c, worth, std::max(c.side ? 0.0f : may_be_own(c), doubt_of(c)), safe};
            const float moved = kind == ActionKind::Shoot ? aside_m(c.last_position) : flat_distance(c.last_position, in_.activity.action.target);
            // Место врага он всё время уточняет, тем сильнее, чем хуже его знал.
            const bool same = moved < n_.same_target_m + c.position_error_m;
            if (safe && same && doing(kind) && moved < nearest) nearest = moved, started = each, started.started = true;
            if (!best.contact || (safe != best.safe ? safe : value(each) > value(best))) best = each;
        }
        // Начал по этому, по нему и продолжает. Но если туда попал неопознанный, а есть цель без сомнений, переходит на неё.
        const bool clearer = best.safe && best.doubt <= 0.0f && started.doubt > 0.0f && value(best) > value(started) + n_.commit_weight;
        if (started.contact && !clearer) return started;
        return best;
    }

    // Насколько цель в стороне от начатой стрельбы. Дальность на слух он знает плохо, а целится всё равно туда же.
    float aside_m(Vec3 target) const {
        const Vec3 to = target - self_.pose.position, aim = in_.activity.action.target - self_.pose.position;
        const float far = std::hypot(aim.x, aim.y);
        if (far <= 0.0f || to.x * aim.x + to.y * aim.y <= 0.0f) return flat_distance(target, in_.activity.action.target);
        return std::abs(to.x * aim.y - to.y * aim.x) / far;
    }

    void shoot() {
        if (!gun_ || self_.loadout.rounds_loaded <= 0) return;
        const Target found = best_target(
            ActionKind::Shoot, n_.shoot_weight,
            [&](const Contact& c) {
                const float far = flat_distance(c.last_position, self_.pose.position) / gun_->range_m;
                return unit(c.confidence) * (is_seen(c) ? 1.0f : n_.guess_share) / (1.0f + far * far);
            },
            [&](const Contact& c) { return friend_probably_in_line(c.last_position) || (!is_seen(c) && is_shot_blocked(c.last_position)); },
            [&](const Contact& c) { return std::max(unknown_in_line(&c, c.last_position), friend_in_line(c.last_position)); });
        const Contact* target = found.contact;
        float best = found.worth;
        const Threat* guess = nullptr;  // стреляют оттуда, но кто, он не видел
        if (!target && worst_ && worst_->can_respond == CanRespond::Yes && worst_->source &&
            flat_distance(*worst_->source, self_.pose.position) >= n_.empty_m) {
            guess = worst_;
            best = n_.guess_share * unit(worst_->confidence);
        }
        if (!target && !guess) return;

        const bool seen = target && is_seen(*target);
        Option& option = make(Intent::Shoot, {ActionKind::Shoot, target ? target->last_position : *guess->source, rising_stance()});
        if (target) option.action.target_stance = target->stance;  // каким запомнил, таким и представляет
        weigh_rising(option);
        option.started = target ? found.started : (doing(ActionKind::Shoot) && aside_m(*guess->source) < n_.same_target_m);
        const float friends_there = friend_in_line(option.action.target);
        if (friends_there > 0.0f) {
            option.add(Argument::Knowledge, -n_.forbid_weight * friends_there, friends_there > 0.5f ? "там свои" : "там могут быть свои");
        }
        if (!seen && is_shot_blocked(option.action.target)) option.add(Argument::Knowledge, -n_.failed_weight, "отсюда туда не попасть");
        const Contact* source = target ? target : contact_at(*guess->source);
        if (source && !source->side) option.add(Argument::Knowledge, -caution() * may_be_own(*source), "не понял, чей он");
        const float unknown = unknown_in_line(source, option.action.target);
        option.add(Argument::Knowledge, -caution() * unknown, "там могут быть свои");
        option.doubt = unknown;
        option.add(Argument::State, -n_.fear_weight * state_.fear, "страшно");
        option.add(Argument::Knowledge, n_.shoot_weight * best, seen ? "вижу врага" : "враг где-то там");
        if (!seen) option.add(Argument::Knowledge, -n_.shoot_weight * (1.0f - n_.guess_share) * n_.blind_share, "цели не видно");
        option.add(Argument::Threat, n_.answer_weight * answerable_, "надо ответить огнём");
        option.add(Argument::Character, n_.shoot_initiative * lean(traits_.initiative),
                   traits_.initiative > 0.5f ? "не любит ждать" : "сам не начинает");
        if (!seen) {
            option.add(Argument::Character, -n_.shoot_discipline * lean(traits_.discipline),
                       traits_.discipline > 0.5f ? "наугад не стреляет" : "стреляет не раздумывая");
        }
        if (friends_ > 0.0f) option.add(Argument::Character, n_.friends_weight * traits_.care * friends_, "прикрывает своих");
        if (doing(ActionKind::Peek)) option.add(Argument::Cover, n_.up_weight, "уже поднялся", true);
        const float pause = n_.pause_s * (1.0f + n_.thrift_pause * thrift_);
        if (in_.since_shot_s && !doing(ActionKind::Shoot)) {
            option.add(Argument::Supplies, -n_.pause_weight * (1.0f - unit(*in_.since_shot_s / pause)), "только что стрелял", true);
        }
        if (!here_) weigh_near_cover(option);
        if (thrift_ > 0.0f) option.add(Argument::Supplies, -n_.thrift_weight * thrift_, "берегу патроны");
    }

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
    float obstacle(const CoverTarget& t) const {
        return n_.forbid_weight * (t.friends + (t.blocked ? 1.0f : 0.0f)) + caution() * (t.own + t.unknown);
    }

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
            const Vec3 place = *in_.order.watch;
            best = {nullptr, place, friend_in_line(place), 0.0f, unknown_in_line(nullptr, place), is_shot_blocked(place)};
        }
        return best;
    }

    // Из того места недавно кто-то подавал признаки жизни.
    bool is_sector_lively() const {
        return std::ranges::any_of(in_.knowledge.contacts, [&](const Contact& c) {
            return !is_friend(c) && !out_of_action(c) && !c.still_since && in_sector(c) && age_s(c) <= n_.cover_calm_s;
        });
    }

    // Приказано прикрыть: прижимает огнём место врага, даже если его не видно. Последний магазин оставляет себе.
    // false: прикрывать нечего, нечем или мешают свои.
    bool cover_by_fire() {
        if (in_.order.kind != OrderKind::Cover || !gun_ || self_.loadout.rounds_loaded <= 0) return false;
        if (self_.loadout.rounds_loaded + self_.loadout.rounds_spare <= gun_->magazine) return false;
        const CoverTarget target = best_cover_target();
        if (!target.enemy && !in_.order.watch) return false;
        // Враг подаёт признаки жизни или давно не слышал пуль: очередь. Притих: держит одиночными.
        const bool first = !in_.since_shot_s || *in_.since_shot_s > n_.cover_calm_s;
        Action action{ActionKind::Shoot, target.place, rising_stance(), target.enemy ? target.enemy->stance : std::nullopt};
        action.rounds = (first || is_sector_lively()) && thrift_ <= 0.0f ? static_cast<std::uint32_t>(n_.cover_burst) : 1u;

        Option& option = make(Intent::CoverFire, action);
        option.started = doing(ActionKind::Shoot) && aside_m(target.place) < n_.same_target_m;
        weigh_rising(option);
        weigh_order(option, 1.0f, "приказано прикрыть");
        option.add(Argument::State, -n_.fear_weight * state_.fear, "страшно");
        option.add(Argument::Knowledge, -n_.forbid_weight * target.friends, "там свои");
        option.add(Argument::Knowledge, -caution() * target.own, "не понял, чей он");
        option.add(Argument::Knowledge, -caution() * target.unknown, "там могут быть свои");
        if (target.blocked) option.add(Argument::Knowledge, -n_.forbid_weight, "отсюда туда не попасть");
        option.doubt = target.unknown;
        if (doing(ActionKind::Peek)) option.add(Argument::Cover, n_.up_weight, "уже поднялся", true);
        if (in_.since_shot_s && !doing(ActionKind::Shoot)) {
            const float pause = n_.pause_s * (1.0f + n_.thrift_pause * thrift_);
            option.add(Argument::Supplies, -n_.pause_weight * (1.0f - unit(*in_.since_shot_s / pause)), "только что стрелял", true);
        }
        if (!here_) weigh_near_cover(option);
        return target.friends <= 0.5f && !target.blocked;
    }

    // На виду под огнём первым делом в ближнее укрытие, остальное потом.
    void weigh_near_cover(Option& option, bool urgent = false) const {
        if (!in_danger()) return;
        float near = 0.0f;
        for (const CoverSpot& spot : in_.covers) {
            if (!spot.is_current && saves(spot.gives, *worst_)) near = std::max(near, 1.0f - unit(spot.path_length_m / n_.near_cover_m));
        }
        // До взрыва считаные секунды: близкое укрытие важнее любого дела на виду.
        if (near > 0.0f) option.add(Argument::Cover, -(urgent ? n_.forbid_weight : n_.unsafe_weight) * near, "сначала в укрытие, оно рядом");
    }

    // Возиться с чем-то, сидя здесь.
    void weigh_staying_busy(Option& option) const {
        weigh_risk(option, risk(option.action.stance, false, here_), "здесь опасно");
        option.add(Argument::State, -n_.suppression_busy * state_.suppression * (is_covered() ? n_.busy_covered : 1.0f), "прижат огнём");
    }

    void reload() {
        if (!gun_ || self_.loadout.rounds_spare <= 0 || self_.loadout.rounds_loaded >= gun_->magazine) return;
        const bool empty = self_.loadout.rounds_loaded <= 0;
        const bool low = static_cast<float>(self_.loadout.rounds_loaded) < n_.reload_low_share * static_cast<float>(gun_->magazine);
        if (!empty && !low) return;
        Option& option = make(Intent::Reload, {ActionKind::Reload, {}, self_.pose.stance});
        weigh_staying_busy(option);
        option.add(Argument::Supplies, empty ? n_.reload_empty : n_.reload_low, empty ? "магазин пуст" : "магазин почти пуст");
        if (!empty && !is_covered()) option.add(Argument::Cover, -n_.unsafe_weight * risk(self_.pose.stance, false, here_), "не на виду же");
        if (empty && in_.order.kind == OrderKind::Cover && best_cover_target().enemy) weigh_order(option, 1.0f, "приказано прикрыть, а магазин пуст");
    }

    // Граната в руке, кольцо выдернуто, назад её не положишь. Бросает туда, куда решил, даже если врага стало видно,
    // не видно вовсе или рядом бьют. Передумает, только если к месту взрыва вышел свой или неопознанный.
    // Пока поднимается или достаёт гранату, чека на месте: решает как обычно.
    bool is_throwing() const {
        const Vec3 burst = in_.activity.action.target;
        return doing(ActionKind::ThrowGrenade) && in_.activity.grenade == GrenadeIn::Hand && !friend_near(burst) &&
               unknown_near(nullptr, burst) <= 0.0f;
    }

    void throw_grenade() {
        if (!grenade_ || self_.loadout.grenades <= 0) return;
        if (is_throwing()) {
            Option& option = make(Intent::Grenade, in_.activity.action);
            option.started = true;
            weigh_rising(option);
            return;
        }
        const auto [target, best, doubt, safe, started] = best_target(
            ActionKind::ThrowGrenade, n_.grenade_weight,
            [&](const Contact& c) {
                if (flat_distance(c.last_position, self_.pose.position) > grenade_->range_m) return 0.0f;
                return unit(c.confidence) * (1.0f - unit(c.position_error_m / n_.grenade_error_m)) *
                       (is_seen(c) ? n_.grenade_visible_share : 1.0f);
            },
            [&](const Contact& c) { return friend_near(c.last_position); }, [&](const Contact& c) { return unknown_near(&c, c.last_position); });
        if (!target) return;
        // Лёжа не бросают: опасность считает сразу для той позы, до которой придётся подняться, а не узнаёт о ней на полпути.
        Option& option = make(Intent::Grenade, {ActionKind::ThrowGrenade, target->last_position, std::min(rising_stance(), Stance::Crouching)});
        weigh_rising(option);
        option.add(Argument::State, -n_.fear_weight * state_.fear, "страшно");
        option.add(Argument::Knowledge, n_.grenade_weight * best, is_seen(*target) ? "враг близко" : "враг рядом, пулей не достать");
        const float nerve = 0.5f * (lean(traits_.composure) + lean(state_.experience));
        option.add(Argument::Character, n_.grenade_nerve * nerve, nerve > 0.0f ? "рука не дрогнет" : "не решается");
        // Без укрытия, которое спасает от осколков, бросать нельзя ближе их разлёта.
        // Бугор, за которым укрыт только лёжа, от осколков не убежище.
        const bool shelter = here_ && (has(here_->gives, Protection::Trench) ||
                                       (has(here_->gives, Protection::Parapet) && here_->stance != Stance::Prone));
        if (!shelter && flat_distance(target->last_position, self_.pose.position) < grenade_->fragments_m) {
            option.add(Argument::Cover, -n_.forbid_weight, "укрыться от осколков негде");
        }
        option.started = started;
        if (!safe) option.add(Argument::Knowledge, -n_.forbid_weight, "там свои");
        const float unknown = unknown_near(target, target->last_position);
        option.add(Argument::Knowledge, -caution() * unknown, "там могут быть свои");
        option.doubt = unknown;
    }

    void bandage() {
        if (self_.loadout.bandages <= 0) return;
        float bleeding = 0.0f;
        for (const Wound& wound : state_.wounds) bleeding = std::max(bleeding, unit(wound.bleeding));
        if (bleeding <= 0.0f) return;
        // Летит мина: бинтовать можно и лёжа.
        Option& option = make(Intent::Bandage, {ActionKind::BandageSelf, {}, incoming_ ? safest_stance() : self_.pose.stance});
        weigh_staying_busy(option);
        option.add(Argument::State, n_.bandage_base + n_.bandage_weight * bleeding, "идёт кровь");
        option.add(Argument::Character, -n_.bandage_endurance * lean(traits_.endurance), traits_.endurance > 0.5f ? "потерпит" : "боль терпит плохо");
        const float heat = std::max(state_.suppression, worst_ ? belief(*worst_) : 0.0f);
        option.add(Argument::Threat, -n_.bandage_later * heat * (1.0f - bleeding) * (doing(ActionKind::BandageSelf) ? n_.bandage_started : 1.0f), "кровь слабая, сейчас не до неё");
        if (!in_danger() || is_covered()) return;
        // На виду не начинает. А начатое бросает, только если рядом есть место лучше: худшая угроза то и дело другая,
        // не от каждой это место закрывает, но лежать с бинтом не опаснее, чем лежать тут же без дела.
        // Под миной ради бинта надо ещё лечь: тогда лучше добежать до окопа рядом. Кто уже лежит, остаётся с бинтом.
        if (doing(ActionKind::BandageSelf)) weigh_near_cover(option, option.action.stance > self_.pose.stance);
        else option.add(Argument::Cover, -n_.forbid_weight, "сначала в укрытие");
    }

    // --- Движение ---

    // Насколько далеко вперёд он думает. Опытный дальше; испуганный видит только ближайшие секунды, и бег кажется ему страшнее.
    float horizon_s() const {
        const float far = n_.horizon_s * factor(state_.experience, n_.horizon_experience) * (1.0f - n_.horizon_fear * state_.fear);
        // Летит мина: всё решится, когда она упадёт. Не успеет добежать, значит, весь этот срок проведёт на открытом.
        return std::min(far, burst_in_s_);
    }

    // Какую долю ближайшего времени он проведёт в движении. Остальное лежит там, куда добрался: это и есть исход дела,
    // и сравнивать надо его, а не один опасный миг с другим.
    float moving_share(float metres, bool crawl) const {
        const float rise = self_.pose.stance == Stance::Prone && !crawl ? n_.rise_s : 0.0f;
        return unit((metres * (crawl ? n_.crawl_slow : 1.0f) / n_.run_mps + rise) / horizon_s());
    }

    // Бежать metres по открытому и оказаться в позе stance на месте there.
    void weigh_move(Option& option, float metres, bool open, float risk_there) const {
        const bool crawl = option.action.stance == Stance::Prone;
        const float time = unit(metres * (crawl ? n_.crawl_slow : 1.0f) / n_.run_full_m);
        const float moving = moving_share(metres, crawl);
        weigh_risk(option, risk(option.action.stance, false, open ? nullptr : here_) * moving + risk_there * (1.0f - moving),
                   open ? "бежать по открытому опасно" : "двигаться опасно");
        // В укрытие и под огнём бежать легче, чем по делу.
        const bool errand = option.intent == Intent::FollowOrder || option.intent == Intent::GoOn;
        // Прыгнуть на два шага легче, чем бежать двадцать метров. По окопу можно и под огнём.
        const float effort = (n_.effort_start + (1.0f - n_.effort_start) * time) * (crawl ? n_.effort_crawl : 1.0f) * (open ? 1.0f : n_.effort_covered);
        option.add(Argument::State, -(errand ? n_.suppression_weight : n_.suppression_move) * state_.suppression * effort, "прижат огнём");
        option.add(Argument::State, -n_.fatigue_move * state_.fatigue * time * factor(traits_.endurance, 1.0f / n_.fatigue_endurance), "нет сил");
        if (underfoot_ > 0.0f) weigh_risk(option, underfoot_, "под ногами мина");
        if (lit_ > 0.0f) weigh_risk(option, lit_, "светло, двигаться нельзя");
        if (crawl || !open || !in_danger()) return;
        if (doing(ActionKind::MoveTo) && in_.activity.action.stance != Stance::Prone) {
            if (in_.activity.elapsed_s >= n_.dash_s) option.add(Argument::Threat, -n_.dash_weight, "рывок затянулся");
        } else if (self_.pose.stance == Stance::Prone) {
            const ActionKind last = in_.activity.action.kind;
            const float rested = last == ActionKind::ChangeStance ? 0.0f : last == ActionKind::Wait ? unit(waited_s() / n_.dash_rest_s) : 1.0f;
            option.add(Argument::State, -n_.dash_weight * (1.0f - rested), "надо отдышаться");
        }
    }

    // Помнит, что там уже кто-то есть, живой или нет: двое на одном месте не поместятся.
    bool is_taken(Vec3 place) const {
        return std::any_of(in_.knowledge.contacts.begin(), in_.knowledge.contacts.end(), [&](const Contact& c) {
            return c.subject && c.confidence >= n_.friend_known_from && c.position_error_m <= n_.friend_error_m &&
                   flat_distance(c.last_position, place) < n_.taken_m;
        });
    }

    void take_cover() {
        if (!in_danger()) return;
        const CoverSpot* best = nullptr;
        float least = 0.0f;
        for (const CoverSpot& spot : in_.covers) {
            if (spot.is_current || is_taken(spot.position)) continue;
            const float time = moving_share(spot.path_length_m, false);
            float cost = risk(Stance::Standing, false, nullptr) * time + risk(std::max(spot.stance, Stance::Crouching), false, &spot) +
                         n_.path_cost * spot.path_length_m + (spot.can_return_fire ? 0.0f : 2.0f * n_.fire_position / care_);
            // Раз уж бежит, не перескакивает между похожими местами.
            if (doing(ActionKind::MoveTo) && flat_distance(spot.position, in_.activity.action.target) < n_.same_place_m) cost -= n_.path_keep;
            if (!best || cost < least) best = &spot, least = cost;
        }
        if (!best) return;
        const float there = risk(std::max(best->stance, Stance::Crouching), false, best);
        const bool from_cover = here_ && is_covered();
        for (const Stance gait : {Stance::Standing, Stance::Prone}) {
            if (gait == Stance::Prone && best->path_length_m > n_.crawl_max_m) continue;
            // Из укрытия в соседнее: пригнувшись.
            const Stance stance = gait == Stance::Standing && from_cover ? Stance::Crouching : gait;
            Option& option = make(Intent::TakeCover, {ActionKind::MoveTo, best->position, stance});
            weigh_move(option, best->path_length_m, true, there);
            if (from_cover) option.add(Argument::Cover, -n_.cover_bonus, "здесь уже укрыт");
            else option.add(Argument::Cover, n_.cover_bonus, "рядом есть укрытие");
            weigh_answering(option, best);
            weigh_leaving(option);
        }
    }

    void follow_order() {
        if (!must_go()) return;
        const float metres = flat_distance(in_.order.place, self_.pose.position);
        Option& option = make(Intent::FollowOrder, {ActionKind::MoveTo, in_.order.place, in_danger() ? Stance::Standing : Stance::Crouching});
        // Добежит и заляжет: в укрытии, если оно там есть.
        const auto spot = std::find_if(in_.covers.begin(), in_.covers.end(), [&](const CoverSpot& s) { return flat_distance(s.position, in_.order.place) < n_.same_place_m; });
        const bool covered = spot != in_.covers.end();
        weigh_move(option, metres, true, risk(covered ? std::max(spot->stance, Stance::Crouching) : Stance::Prone, false, covered ? &*spot : nullptr));
        weigh_order(option, 1.0f, "приказ");
        if (!is_covered()) weigh_near_cover(option);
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

    void retreat() {
        if (!in_danger()) return;
        std::optional<Vec3> best;
        // Уже отходит, если бежит в знакомое место подальше от врага, а не просто в укрытие.
        const auto& familiar = in_.knowledge.familiar;
        const bool going_back = doing(ActionKind::MoveTo) && gain_m(in_.activity.action.target) > 0.0f &&
                                std::any_of(familiar.begin(), familiar.end(), [&](const FamiliarArea& area) {
                                    return area.center == in_.activity.action.target;
                                });
        if (going_back) {
            best = in_.activity.action.target;  // уже отходит: идёт туда, куда решил
        } else {
            float most = n_.retreat_gain_m;
            for (const FamiliarArea& area : in_.knowledge.familiar) {
                if (flat_distance(area.center, self_.pose.position) > n_.retreat_max_m) continue;
                const float gain = gain_m(area.center);
                if (gain > most) best = area.center, most = gain;
            }
        }
        if (!best) return;
        const float metres = flat_distance(*best, self_.pose.position);
        const bool panic = state_.fear_stage == FearStage::Apathetic;
        // Бегом или ползком, смотря в какой позе его здесь не видно. В панике не выбирает.
        for (const Stance gait : {Stance::Standing, Stance::Prone}) {
            if (gait == Stance::Prone && panic) continue;
            const bool hidden = covered_from(*worst_, std::max(gait, Stance::Crouching), here_);
            if (gait == Stance::Prone && !hidden && metres > n_.crawl_max_m) continue;
            const Stance stance = gait == Stance::Standing && hidden && !panic ? Stance::Crouching : gait;
            weigh_retreat(make(Intent::Retreat, {ActionKind::MoveTo, *best, stance}), metres, hidden);
        }
    }

    void weigh_retreat(Option& option, float metres, bool hidden) const {
        weigh_move(option, metres, !hidden, risk(std::max(option.action.stance, Stance::Crouching), false, here_));
        const float fear = std::max(0.0f, state_.fear - n_.retreat_fear_from) / (1.0f - n_.retreat_fear_from);
        option.add(Argument::State, n_.retreat_weight * fear * factor(state_.experience, 1.0f / n_.retreat_experience), "страшно оставаться");
        if (can_answer(*worst_) && worst_->source) {
            const float close = 1.0f - unit(flat_distance(*worst_->source, self_.pose.position) / n_.retreat_close_m);
            option.add(Argument::Threat, n_.retreat_threat * belief(*worst_) * close, "враг слишком близко");
        }
        if (!hidden) weigh_near_cover(option);
        option.add(Argument::Cover, -n_.retreat_cost, "место бросать нельзя");
        option.add(Argument::Character, n_.retreat_initiative * lean(traits_.initiative),
                   traits_.initiative > 0.5f ? "легко меняет место" : "с места сам не уйдёт");
        if (friends_ > 0.0f) option.add(Argument::Character, -n_.friends_stay * traits_.care * friends_, "своих не бросит");
        if (gun_ && self_.loadout.rounds_loaded + self_.loadout.rounds_spare <= 0) {
            option.add(Argument::Supplies, n_.no_ammo_retreat, "патронов нет");
        }
        weigh_leaving(option);
    }

    bool matches(const Option& option) const {
        const Action &a = option.action, &b = in_.activity.action;
        if (!running_ || a.kind != b.kind) return false;
        switch (a.kind) {
            case ActionKind::MoveTo:  // пригнувшись или в рост, он всё равно уже бежит
                return (a.stance == Stance::Prone) == (b.stance == Stance::Prone) && flat_distance(a.target, b.target) < n_.same_place_m;
            case ActionKind::ChangeStance: return a.stance == b.stance;
            case ActionKind::Wait: return a.target == b.target || a.target == Vec3{};  // дождался взрыва и лежит дальше
            // Другая цель это другое дело. И своё дело не продолжает, если туда вышел свой.
            case ActionKind::Shoot: return option.started && !friend_probably_in_line(b.target);
            case ActionKind::ThrowGrenade: return option.started && !friend_near(b.target);
            case ActionKind::Peek:   // повернуть голову это не новое дело, а оглянуться новое
                return flat_distance(a.target, b.target) < n_.look_turn_m;
            default: return true;
        }
    }

    // Бежит туда, чего в списке вариантов сейчас нет: например, навигация перестала отдавать это место.
    void go_on() {
        if (!doing(ActionKind::MoveTo) || (in_danger() && is_taken(in_.activity.action.target))) return;
        if (std::any_of(options_.begin(), options_.end(), [&](const Option& o) { return matches(o); })) return;
        // Приказное место он уже достиг, а отход без опасности окончен.
        if (!in_danger() || (in_.order.kind != OrderKind::None && inside_order(in_.activity.action.target) && inside_order(self_.pose.position))) return;
        Option& option = make(Intent::GoOn, in_.activity.action);
        weigh_move(option, flat_distance(in_.activity.action.target, self_.pose.position), !is_covered(), risk(Stance::Prone, false, nullptr));
        weigh_leaving(option);
    }

    // Начал перевязываться, а вокруг тихо: лежать тут же без бинта или оглядываться незачем.
    bool is_treating_in_quiet() const { return doing(ActionKind::BandageSelf) && state_.suppression < n_.bandage_quiet; }

    void commit() {
        for (Option& option : options_) option.current = matches(option);
        // Туда вышел неопознанный: решает заново, как будто ещё не начинал. Почти наверняка чужой решимости почти не сбивает.
        float sure = 1.0f;
        for (const Option& option : options_) {
            if (option.current) sure = std::min(sure, unit(1.0f - 2.0f * option.doubt / n_.unknown_own));
        }
        // Встаёт, высовывается и целится он дольше первого мига, а бросить перед самым выстрелом значит рисковать зря.
        const bool aiming = doing(ActionKind::Shoot) && !(in_.since_shot_s && *in_.since_shot_s <= in_.activity.elapsed_s);
        // Поднялся только что: сразу не передумывает. На открытом месте не поднимаются, там под огнём падают.
        // Пуля рядом решимость сбивает.
        const bool just_up = running_ && is_raised(in_.activity.action.kind) && (aiming || in_.activity.elapsed_s < n_.commit_first_s) && !incoming_ &&
                             !just_fired_at_ && !(doing(ActionKind::ThrowGrenade) && state_.suppression >= n_.fresh_from) &&
                             (here_ || self_.pose.stance == Stance::Prone);
        // Его место и так спасает: бежать в соседнее значит сразу спрятаться. Бугор, за которым можно только лежать, не в счёт.
        const bool sheltered = here_ && here_->stance != Stance::Prone && (!worst_ || covered_from(*worst_, here_->stance, here_));
        const auto can_wait = [&](const Option& option) {
            switch (option.intent) {
                case Intent::Reload: case Intent::Bandage: return false;
                case Intent::TakeCover: return sheltered;
                // Выглянул, чтобы решить, что делать. А начатую очередь или бросок на другое такое же не меняет.
                case Intent::Look: case Intent::Shoot: case Intent::CoverFire: case Intent::Grenade: return !doing(ActionKind::Peek);
                default: return true;
            }
        };
        // Ложится или пригибается: это меньше секунды, и на полпути стрелять не встаёт.
        const bool going_down = doing(ActionKind::ChangeStance) && in_.activity.elapsed_s < n_.commit_first_s;
        // Побежал: первые шаги не раздумывает, даже если стреляют. На полпути опаснее, чем там или тут.
        const bool set_off = doing(ActionKind::MoveTo) && in_.activity.elapsed_s < n_.commit_first_s && !incoming_;
        // Побежал по приказу: добегает. Останавливают только срыв, летящая мина и то, что рывок затянулся.
        const bool rushing = doing(ActionKind::MoveTo) && in_.activity.action.stance == Stance::Standing && in_.order.kind != OrderKind::None &&
                             flat_distance(in_.activity.action.target, in_.order.place) < n_.same_place_m && in_.activity.elapsed_s < n_.dash_s && !incoming_;
        const bool throwing = is_throwing();
        const bool treating = is_treating_in_quiet();
        for (Option& option : options_) {
            if (throwing && !option.current) option.add(Argument::State, -n_.forbid_weight, "граната уже в руке", true);
            const bool idle = option.action.kind == ActionKind::Wait || option.action.kind == ActionKind::Peek;
            if (treating && idle) option.add(Argument::State, -n_.commit_first, "начатое доводит до конца", true);
            if (rushing && !option.current) option.add(Argument::State, -n_.forbid_weight, "начатый рывок доводит до конца", true);
            if (set_off && !option.current) option.add(Argument::State, -n_.commit_first, "начатое доводит до конца", true);
            if (going_down && is_raised(option.action.kind)) option.add(Argument::State, -n_.commit_first, "начатое доводит до конца", true);
            if (just_up && !option.current && can_wait(option)) option.add(Argument::State, -n_.commit_first * sure, in_.activity.elapsed_s < n_.commit_first_s ? "только что поднялся" : "уже целится", true);
            if (!option.current || option.action.kind == ActionKind::Wait) continue;
            option.add(Argument::Character, n_.commit_weight * sure * factor(traits_.discipline, n_.commit_discipline), "начатое доводит до конца", true);
        }
    }

    // Только что не получилось: сразу то же самое не повторяет.
    void learn_from_failure() {
        if (in_.activity.phase != ActionPhase::Failed) return;
        for (Option& option : options_) {
            if (option.action.kind == in_.activity.action.kind && option.action.kind != ActionKind::Wait &&
                option.action.kind != ActionKind::ChangeStance) {
                option.add(Argument::Knowledge, -n_.failed_weight, "только что не вышло");
            }
        }
    }

    // Третья ступень страха: замереть или бежать. Остальные доводы остаются, но их почти не слышно.
    void break_down() {
        if (state_.fear_stage != FearStage::Apathetic) return;
        for (Option& option : options_) {
            if (option.intent == Intent::Hide) {
                option.add(Argument::State, n_.freeze_weight, "оцепенел от страха");
            } else if (option.intent == Intent::Retreat) {
                const float legs = 0.5f * (lean(traits_.initiative) - lean(traits_.discipline));
                option.add(Argument::State, n_.freeze_weight + n_.panic_run * legs - n_.panic_run_from, "паника, бежит");
            } else {
                option.add(Argument::State, -n_.freeze_weight, "сорвался от страха");
            }
        }
    }

    void act_on_impulse() {
        Random random = in_.random;
        const float size = n_.impulse * (1.0f + n_.impulse_fatigue * state_.fatigue);
        const bool treating = is_treating_in_quiet();
        for (Option& option : options_) {
            // Изредка порыв сильный, но с перевязки в тишине он не сбивает.
            const bool strong = random.chance(n_.impulse_rare) && !treating;
            const float swing = random.between(-1.0f, 1.0f);
            option.add(Argument::State, swing * (strong ? n_.impulse_strong : size), impulse_note);
        }
    }

    Decision choose() {
        // Один вариант на намерение: бежать или ползти это один вопрос, в ответе лучший способ.
        std::stable_sort(options_.begin(), options_.end(), [](const Option& a, const Option& b) { return a.score() > b.score(); });
        std::vector<const Option*> order;
        for (const Option& option : options_) {
            if (std::none_of(order.begin(), order.end(), [&](const Option* o) { return o->intent == option.intent; })) order.push_back(&option);
        }
        const Option& chosen = *order.front();
        // «Затаиться» и «выглянуть» есть всегда. Почему прячется, понятнее всего в сравнении с тем, чтобы подняться.
        const auto other = std::find_if(order.begin() + 1, order.end(),
                                        [&](const Option* o) { return chosen.intent != Intent::Hide || is_raised(o->action.kind); });
        const Option& second = **other;

        Decision decision;
        // Перевязку продолжает, но ложится: это уже другое поручение телу, сделанное при этом не пропадает.
        const bool lower = chosen.action.kind == ActionKind::BandageSelf && chosen.action.stance > std::max(self_.pose.stance, in_.activity.action.stance);
        decision.keep_current = chosen.current && !lower;
        decision.action = decision.keep_current ? in_.activity.action : chosen.action;
        decision.score = chosen.score();
        decision.reason = {text(phrases(chosen.intent, chosen.action).chosen, advantage(chosen, second)), chosen.arguments()};
        for (std::size_t i = 1; i < order.size() && decision.rejected.size() < n_.rejected_max; ++i) {
            const Option& option = *order[i];
            decision.rejected.push_back({option.action, option.score(),
                                         {text(phrases(option.intent, option.action).rejected, advantage(chosen, option)), option.arguments()}});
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

    bool running_ = false;
    const CoverSpot* here_ = nullptr;  // укрытие под ним, даже если сейчас он из него поднялся
    const Threat* worst_ = nullptr;
    float answerable_ = 0.0f;
    float underfoot_ = 0.0f;
    float lit_ = 0.0f;
    bool incoming_ = false;
    float burst_in_s_ = std::numeric_limits<float>::max();
    bool just_fired_at_ = false;
    float friends_ = 0.0f;  // насколько уверен, что свои рядом
    float care_ = 0.0f;     // сколько весит полная опасность
    float order_ = 0.0f, trust_ = 0.0f, risk_limit_ = 0.0f;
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
