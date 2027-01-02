#include "callsign/state/state.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <string>
#include <utility>

#include "callsign/contracts/formulas.hpp"

namespace callsign {
namespace {

// Часы и сутки копятся раз в столько секунд: прибавка за 1/20 с теряется при округлении float.
constexpr int slow_step_s = 10;
constexpr float seconds_per_day = 86400.0f;

// Доля пути, пройденная за dt, если за tau остаётся 1/e.
float share(float dt, float tau) { return 1.0f - std::exp(-dt / tau); }

struct Numbers {
    float suppression_step, suppression_jitter, suppression_fall_s, suppression_composure, suppression_experience;
    float fear_answerable, fear_unanswered, answer_rarely, answer_sometimes, fear_crowd, fear_step, fear_step_jitter, fear_step_wound;
    float fear_rise_s, fear_fall_s, fear_noise;
    float fear_composure, fear_experience, fear_initiative, fear_speed_composure, doubt_observation;
    float fear_stress, fear_fatigue, trust_relief, busy_relief, busy_window_s, company_relief, company_care;
    float near_m, buddy_relief, buddy_loss, alone_fear, late_fear, blast_fear, blast_near_m;
    float self_focused_from, self_focused_until, self_focused_discipline;
    float apathetic_from, apathetic_until, apathetic_stress;
    float freshness_per_day, fatigue_effort, fatigue_rest_s, fatigue_endurance;
    float stress_per_day, stress_rest_days, stress_rest_fear, stress_rest_fatigue;
    float bleed_out_s, bleed_power, fatal_severity, incapacitating_severity, incapacitating_blood;

    explicit Numbers(const ParameterTable& table) {
        const auto read = [&](const char* name, float& into, float min, float max) {
            into = static_cast<float>(table.at(name).value);
            if (!(into >= min && into <= max)) throw std::invalid_argument(std::string("состояние: не подходит ") + name);
        };
        const auto part = [&](const char* name, float& into) { read(name, into, 0.0f, 1.0f); };
        const auto time = [&](const char* name, float& into) { read(name, into, 0.1f, 1e7f); };
        const auto spread = [&](const char* name, float& into) { read(name, into, 1.0f, 10.0f); };
        const auto gain = [&](const char* name, float& into) { read(name, into, 0.0f, 10.0f); };

        part("suppression_step", suppression_step);
        part("suppression_jitter", suppression_jitter);
        time("suppression_fall_s", suppression_fall_s);
        spread("suppression_composure", suppression_composure);
        spread("suppression_experience", suppression_experience);

        part("fear_answerable", fear_answerable);
        part("fear_unanswered", fear_unanswered);
        part("answer_rarely", answer_rarely);
        part("answer_sometimes", answer_sometimes);
        part("fear_crowd", fear_crowd);
        part("fear_step", fear_step);
        part("fear_step_jitter", fear_step_jitter);
        part("fear_step_wound", fear_step_wound);
        time("fear_rise_s", fear_rise_s);
        time("fear_fall_s", fear_fall_s);
        part("fear_noise", fear_noise);
        spread("fear_composure", fear_composure);
        spread("fear_experience", fear_experience);
        spread("fear_initiative", fear_initiative);
        spread("fear_speed_composure", fear_speed_composure);
        spread("doubt_observation", doubt_observation);
        gain("fear_stress", fear_stress);
        gain("fear_fatigue", fear_fatigue);
        part("trust_relief", trust_relief);
        part("busy_relief", busy_relief);
        time("busy_window_s", busy_window_s);
        part("company_relief", company_relief);
        spread("company_care", company_care);

        read("near_m", near_m, 0.1f, 1000.0f);
        part("buddy_relief", buddy_relief);
        gain("buddy_loss", buddy_loss);
        gain("alone_fear", alone_fear);
        gain("late_fear", late_fear);
        gain("blast_fear", blast_fear);
        read("blast_near_m", blast_near_m, 0.1f, 1000.0f);

        part("self_focused_from", self_focused_from);
        part("self_focused_until", self_focused_until);
        spread("self_focused_discipline", self_focused_discipline);
        part("apathetic_from", apathetic_from);
        part("apathetic_until", apathetic_until);
        part("apathetic_stress", apathetic_stress);

        read("freshness_per_day", freshness_per_day, 0.01f, 0.99f);
        read("fatigue_effort", fatigue_effort, 1.0f, 100.0f);
        time("fatigue_rest_s", fatigue_rest_s);
        spread("fatigue_endurance", fatigue_endurance);

        gain("stress_per_day", stress_per_day);
        time("stress_rest_days", stress_rest_days);
        part("stress_rest_fear", stress_rest_fear);
        part("stress_rest_fatigue", stress_rest_fatigue);

        time("bleed_out_s", bleed_out_s);
        read("bleed_power", bleed_power, 1.0f, 5.0f);
        part("fatal_severity", fatal_severity);
        part("incapacitating_severity", incapacitating_severity);
        part("incapacitating_blood", incapacitating_blood);

        // Иначе ступени страха перепутаются местами.
        const float highest = self_focused_from * self_focused_discipline;
        if (!(self_focused_until < self_focused_from && apathetic_until < apathetic_from - apathetic_stress &&
              highest < apathetic_from - apathetic_stress && self_focused_until * self_focused_discipline < apathetic_until)) {
            throw std::invalid_argument("состояние: ступени страха должны идти по порядку");
        }
    }
};

// Насколько это рядом: 1 вплотную, 0.5 на расстоянии half_m, вдвое дальше почти 0.
float nearness(float distance_m, float half_m) {
    const float square = (distance_m / half_m) * (distance_m / half_m);
    return 1.0f / (1.0f + square * square);
}

// Насколько близкий пролёт прижимает: 0.5 на расстоянии half_m, 0.9 на strong_m.
struct WeaponEffect {
    float half_m = 1.0f;
    float steepness = 1.0f;
    bool explosive = false;
    float unanswered = 0.0f;  // 0: этому оружию можно ответить, 1: нельзя

    float at(float distance_m) const { return 1.0f / (1.0f + std::pow(std::max(distance_m, 0.0f) / half_m, steepness)); }
};

WeaponEffect weapon_effect(const WeaponType& weapon) {
    const auto half = static_cast<float>(weapon.numbers.at("suppression_half_m").value);
    const auto strong = static_cast<float>(weapon.numbers.at("suppression_strong_m").value);
    if (!(strong > 0.0f && strong < half)) {
        throw std::invalid_argument("состояние: у оружия " + weapon.name + " должно быть 0 < suppression_strong_m < suppression_half_m");
    }
    WeaponEffect effect;
    effect.half_m = half;
    effect.steepness = std::log(9.0f) / std::log(half / strong);
    effect.explosive = weapon.kind != WeaponKind::SmallArm;
    effect.unanswered = weapon.kind == WeaponKind::Mortar ? 1.0f : 0.0f;
    return effect;
}

bool is_busy(const ActionProgress& activity) {
    return activity.phase == ActionPhase::Running && activity.action.kind != ActionKind::Wait &&
           activity.action.kind != ActionKind::ChangeStance;
}

// Сильнее всего занимает силы бег.
bool is_effort(const ActionProgress& activity) {
    return activity.phase == ActionPhase::Running && activity.action.kind == ActionKind::MoveTo;
}

class State final : public StatePart {
public:
    State(const Catalog& catalog, const ParameterTable& numbers) : n_(numbers) {
        for (const WeaponType& weapon : catalog.weapons) weapons_.push_back(weapon_effect(weapon));
    }

    FighterState update(const StateInput& in) const override {
        if (!in.side) throw std::invalid_argument("состояние: не сказано, за кого боец");
        FighterState state = in.previous;
        if (state.condition == Condition::Dead) return state;
        const bool awake = state.condition == Condition::Active;

        if (awake) {
            calm_down(in, state);
            feel_events(in, state);
        }
        treat_and_wound(in, state);
        bleed(in, state);
        if (state.condition == Condition::Active) state.fear_stage = stage(in.character, state);
        if (awake && in.clock.tick % (static_cast<Tick>(slow_step_s) * in.clock.ticks_per_second) == 0) wear(in, state);
        return state;
    }

private:
    // 0: ответить можно, 1: нельзя.
    float unanswered(CanRespond can_respond) const {
        switch (can_respond) {
            case CanRespond::No: return 1.0f;
            case CanRespond::Rarely: return n_.answer_rarely;
            case CanRespond::Sometimes: return n_.answer_sometimes;
            case CanRespond::Yes: return 0.0f;
        }
        return 0.0f;
    }

    // Насколько сильно пугает именно этого бойца и именно сейчас. Множитель к опасности.
    // occupied: какую долю последнего времени он занят делом. Дело отвлекает и тогда, когда он на миг пригнулся.
    float fearfulness(const StateInput& in, float occupied) const {
        const Character& c = in.character;
        const FighterState& s = in.previous;
        float company = 0.0f;  // помнит ли, что рядом свои. Расстояние до них сюда не приходит
        for (const Contact& contact : in.knowledge.contacts) {
            const bool down = contact.condition && *contact.condition != Condition::Active;  // убитый и раненый не успокаивают
            if (contact.side == in.side && !down) company = std::max(company, unit(contact.confidence));
        }
        float result = factor(c.composure, 1.0f / n_.fear_composure) * factor(s.experience, 1.0f / n_.fear_experience);
        result *= 1.0f + n_.fear_stress * s.stress;
        result *= 1.0f + n_.fear_fatigue * s.fatigue;
        result *= 1.0f - n_.trust_relief * s.trust_in_commander;
        result *= 1.0f - unit(n_.company_relief * factor(c.care, n_.company_care)) * company;
        result *= 1.0f - n_.busy_relief * occupied;
        return result * people_matter(in);
    }

    // Что к страху прибавляют друг и личный страх за людей. Обо всех судит по памяти.
    float people_matter(const StateInput& in) const {
        const Character& c = in.character;
        const bool fears_for_people = c.personal_fear == PersonalFear::BeingAlone || c.personal_fear == PersonalFear::BeingLate;
        if (!c.buddy && !fears_for_people) return 1.0f;
        float beside = 0.0f, buddy_beside = 0.0f, buddy_down = 0.0f, far_wounded = 0.0f;
        for (const Contact& contact : in.knowledge.contacts) {
            if (contact.side != in.side) continue;
            const float sure = unit(contact.confidence);
            const float near = in.position ? nearness(length(contact.last_position - *in.position), n_.near_m) : 1.0f;
            const Condition condition = contact.condition.value_or(Condition::Active);
            const bool is_buddy = c.buddy && contact.subject == c.buddy;
            if (condition == Condition::Active) {
                beside = std::max(beside, sure * near);
                if (is_buddy) buddy_beside = sure * near;
            } else if (is_buddy) {
                buddy_down = sure;
            }
            if (condition == Condition::Incapacitated) far_wounded = std::max(far_wounded, sure * (1.0f - near));
        }
        float result = (1.0f - n_.buddy_relief * buddy_beside) * (1.0f + n_.buddy_loss * buddy_down);
        if (c.personal_fear == PersonalFear::BeingAlone) result *= 1.0f + n_.alone_fear * (1.0f - beside);
        if (c.personal_fear == PersonalFear::BeingLate) result *= 1.0f + n_.late_fear * far_wounded;
        return result;
    }

    // Страх, к которому ведёт опасность. Тем, кто привык действовать сам, бессилие тяжелее.
    float scare(const Character& c, float danger, float without_answer) const {
        return unit(danger) * (n_.fear_answerable + n_.fear_unanswered * without_answer * factor(c.initiative, n_.fear_initiative));
    }

    void calm_down(const StateInput& in, FighterState& state) const {
        const Character& c = in.character;
        const float dt = in.clock.dt();

        const float hold = factor(c.composure, 1.0f / n_.suppression_composure) *
                           factor(state.experience, 1.0f / n_.suppression_experience);
        state.suppression -= state.suppression * share(dt, n_.suppression_fall_s * hold);

        state.occupied += ((is_busy(in.activity) ? 1.0f : 0.0f) - state.occupied) * share(dt, n_.busy_window_s);

        // Сильнее всего пугает худшая угроза, остальные добавляют часть.
        float worst = 0.0f, sum = 0.0f;
        for (const Threat& threat : in.knowledge.threats) {
            // Наблюдательному и сомнительная угроза кажется настоящей, отсюда ложные тревоги.
            const float belief = std::pow(unit(threat.confidence), factor(c.observation, 1.0f / n_.doubt_observation));
            const float fear = scare(c, threat.danger * belief, unanswered(threat.can_respond));
            worst = std::max(worst, fear);
            sum += fear;
        }
        const float target = unit((worst + n_.fear_crowd * (sum - worst)) * fearfulness(in, state.occupied));
        const float speed = factor(c.composure, n_.fear_speed_composure);
        const float tau = target > state.fear ? n_.fear_rise_s * speed : n_.fear_fall_s / speed;
        state.fear += (target - state.fear) * share(dt, tau);
        // Колебания вокруг среднего с разбросом fear_noise: один и тот же человек держится то лучше, то хуже.
        Random random = in.random;
        const float swing = (random.unit() - 0.5f) * std::sqrt(12.0f);
        state.fear = unit(state.fear + target * n_.fear_noise * std::sqrt(2.0f * dt / tau) * swing);
    }

    void feel_events(const StateInput& in, FighterState& state) const {
        // Один взрыв может дать несколько событий: сам взрыв и осколки. Считаем его за одно, по ближайшему.
        std::vector<std::pair<WeaponId, float>> explosions;
        Random random = in.random;
        random.unit();  // первое число уже взято для колебаний страха
        for (const EventBody& event : in.own_events) {
            WeaponId weapon;
            float distance_m = 0.0f;
            if (const auto* miss = std::get_if<NearMiss>(&event)) {
                weapon = miss->weapon;
                distance_m = miss->distance_m;
            } else if (const auto* hit = std::get_if<Hit>(&event)) {
                weapon = hit->weapon;
            } else {
                continue;
            }
            if (!weapons_.at(weapon.value).explosive) {
                feel(in, state, weapon, distance_m, random);
                continue;
            }
            const auto same = std::find_if(explosions.begin(), explosions.end(), [&](const auto& e) { return e.first == weapon; });
            if (same == explosions.end()) explosions.emplace_back(weapon, distance_m);
            else same->second = std::min(same->second, distance_m);
        }
        for (const auto& [weapon, distance_m] : explosions) feel(in, state, weapon, distance_m, random);
    }

    void feel(const StateInput& in, FighterState& state, WeaponId id, float distance_m, Random& random) const {
        const WeaponEffect& weapon = weapons_[id.value];
        const float closeness = weapon.at(distance_m);
        const float push = closeness * n_.suppression_step * random.between(1.0f - n_.suppression_jitter, 1.0f + n_.suppression_jitter);
        state.suppression += (1.0f - state.suppression) * unit(push);
        const float step = n_.fear_step * random.between(1.0f - n_.fear_step_jitter, 1.0f + n_.fear_step_jitter);
        float nerves = fearfulness(in, state.occupied);
        if (weapon.explosive && in.character.personal_fear == PersonalFear::CloseBlast) {
            nerves *= 1.0f + n_.blast_fear * nearness(distance_m, n_.blast_near_m);
        }
        frighten(state, unit(scare(in.character, closeness, weapon.unanswered) * nerves), step);
    }

    // Событие подталкивает страх к уровню, но выше этого уровня не поднимает.
    static void frighten(FighterState& state, float level, float step) {
        state.fear += std::max(0.0f, level - state.fear) * unit(step);
    }

    void treat_and_wound(const StateInput& in, FighterState& state) const {
        for (const EventBody& event : in.own_events) {
            if (const auto* aid = std::get_if<SelfAid>(&event)) {
                if (aid->wound_index >= state.wounds.size()) continue;
                float& bleeding = state.wounds[aid->wound_index].bleeding;
                bleeding = std::max(0.0f, bleeding - std::max(0.0f, aid->bleeding_stopped));
            }
            const auto* hit = std::get_if<Hit>(&event);
            if (!hit || (hit->wound.severity <= 0.0f && hit->wound.bleeding <= 0.0f)) continue;
            const Wound wound{hit->wound.region, unit(hit->wound.severity), unit(hit->wound.bleeding)};
            state.wounds.push_back(wound);
            if (state.condition == Condition::Active) {
                // На рану огнём не ответишь, и чем она тяжелее, тем резче испуг.
                frighten(state, unit(scare(in.character, 1.0f, 1.0f) * fearfulness(in, state.occupied)), n_.fear_step_wound + wound.severity);
            }
            const bool vital = wound.region == BodyRegion::Head || wound.region == BodyRegion::Torso;
            if (vital && wound.severity >= n_.fatal_severity) state.condition = Condition::Dead;
        }
    }

    void bleed(const StateInput& in, FighterState& state) const {
        float untouched = 1.0f, flow = 0.0f;
        for (const Wound& wound : state.wounds) {
            untouched *= 1.0f - wound.severity;
            flow += std::pow(wound.bleeding, n_.bleed_power);
        }
        state.blood_loss = unit(state.blood_loss + flow * in.clock.dt() / n_.bleed_out_s);
        if (state.condition == Condition::Dead) return;
        if (state.blood_loss >= 1.0f) {
            state.condition = Condition::Dead;
        } else if (1.0f - untouched >= n_.incapacitating_severity || state.blood_loss >= n_.incapacitating_blood) {
            state.condition = Condition::Incapacitated;
        }
    }

    // Назад ступень отпускает ниже, чем взяла: иначе боец на границе менялся бы каждый шаг.
    FearStage stage(const Character& c, const FighterState& s) const {
        const bool was_apathetic = s.fear_stage == FearStage::Apathetic;
        const bool was_focused = was_apathetic || s.fear_stage == FearStage::SelfFocused;
        const float apathetic = was_apathetic ? n_.apathetic_until : n_.apathetic_from - n_.apathetic_stress * s.stress;
        const float focused = (was_focused ? n_.self_focused_until : n_.self_focused_from) *
                              factor(c.discipline, n_.self_focused_discipline);
        if (s.fear >= apathetic) return FearStage::Apathetic;
        return s.fear >= focused ? FearStage::SelfFocused : FearStage::Composed;
    }

    // Усталость и стресс. Сна в бою нет, поэтому отдых возвращает только то, что отняла нагрузка.
    void wear(const StateInput& in, FighterState& state) const {
        constexpr auto dt = static_cast<float>(slow_step_s);
        state.hours_awake += dt / 3600.0f;

        const float per_day = -std::log(1.0f - n_.freshness_per_day) * factor(in.character.endurance, 1.0f / n_.fatigue_endurance);
        const float from_no_sleep = 1.0f - std::exp(-per_day * state.hours_awake / 24.0f);
        const bool resting = !is_busy(in.activity) && state.fear_stage == FearStage::Composed;
        if (resting && state.fatigue > from_no_sleep) {
            state.fatigue -= (state.fatigue - from_no_sleep) * share(dt, n_.fatigue_rest_s);
        } else {
            const float effort = is_effort(in.activity) ? n_.fatigue_effort : 1.0f;
            state.fatigue += (1.0f - state.fatigue) * (1.0f - std::exp(-per_day * effort * dt / seconds_per_day));
        }

        if (resting && state.fear <= n_.stress_rest_fear && state.fatigue <= n_.stress_rest_fatigue) {
            state.stress -= state.stress * share(dt, n_.stress_rest_days * seconds_per_day);
        } else {
            state.stress += (1.0f - state.stress) * state.fear * n_.stress_per_day * dt / seconds_per_day;
        }
        state.fatigue = unit(state.fatigue);
        state.stress = unit(state.stress);
    }

    Numbers n_;
    std::vector<WeaponEffect> weapons_;
};

}  // namespace

std::unique_ptr<StatePart> make_state(const Catalog& catalog, const ParameterTable& numbers) {
    return std::make_unique<State>(catalog, numbers);
}

}  // namespace callsign
