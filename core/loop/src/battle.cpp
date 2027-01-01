#include "callsign/loop/battle.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <string>
#include <utility>

#include "callsign/contracts/body_shape.hpp"
#include "callsign/contracts/digest.hpp"

namespace callsign {
namespace {

void require(bool ok, const std::string& message) {
    if (!ok) throw std::invalid_argument(message);
}

void check_settings(const LoopSettings& s) {
    require(s.ticks_per_second > 0, "ticks_per_second должно быть больше нуля");
    require(s.think_under_fire_ticks > 0 && s.think_contact_ticks > 0 && s.think_quiet_ticks > 0,
            "частота решений должна быть больше нуля");
    require(s.nearby_cell_m > 0.0f, "nearby_cell_m должно быть больше нуля");
    require(s.path_searches_per_tick > 0, "path_searches_per_tick должно быть больше нуля");
}

void check_parts(const Parts& p) {
    require(p.terrain && p.navigation && p.perception && p.knowledge && p.state && p.decision && p.actions &&
                p.ballistics && p.journal,
            "не все части подключены");
}

void check_flares(const std::vector<ScriptedFlare>& flares, const std::vector<FlareType>& types, const Terrain& terrain) {
    for (const FlareType& type : types) {
        for (const char* name : {"burn_time_s", "descent_mps", "intensity_cd"}) {
            require(type.numbers.contains(name), "у осветительной мины " + type.name + " нет числа " + name);
        }
    }
    for (const ScriptedFlare& flare : flares) {
        require(flare.tick >= 1, "осветительная мина не может загореться раньше первого шага");
        require(flare.type.value < types.size(), "в каталоге нет такой осветительной мины");
        require(is_finite(flare.position), "у осветительной мины положение не число");
        // Факел на земле не считаем, поэтому он должен догореть в воздухе.
        const ParameterTable& numbers = types[flare.type.value].numbers;
        const double lowest = static_cast<double>(flare.position.z) -
                              numbers.at("burn_time_s").value * numbers.at("descent_mps").value;
        const Vec2 place = ground(flare.position);
        const float land = terrain.contains(place) ? terrain.height_at(place) : 0.0f;
        require(lowest >= static_cast<double>(land), "осветительная мина загорелась слишком низко: она упадёт раньше, чем догорит");
    }
}

void check_position(const Body& body) {
    if (!is_finite(body.pose.position)) {
        throw std::logic_error("у бойца " + std::to_string(body.id.value) + " положение не число");
    }
}

}  // namespace

Battle::Battle(BattleSetup setup, Parts parts, const Catalog& catalog, LoopSettings settings)
    : setup_(std::move(setup)),
      parts_(std::move(parts)),
      body_shapes_(catalog.body),
      flare_types_(catalog.flares),
      settings_((check_settings(settings), settings)),
      workers_(settings.threads) {
    check_parts(parts_);
    check_flares(setup_.scripted_flares, flare_types_, *parts_.terrain);
    require(std::isfinite(setup_.environment.haze_visibility_m) && setup_.environment.haze_visibility_m >= 0.0f,
            "видимость в дымке должна быть числом не меньше нуля");
    require(body_shapes_.complete(), "в каталоге не для всех поз есть размеры тела");
    clock_.ticks_per_second = settings_.ticks_per_second;

    const std::size_t count = setup_.fighters.size();
    for (std::size_t i = 0; i < count; ++i) {
        const FighterSpec& spec = setup_.fighters[i];
        const FighterId id{static_cast<std::uint32_t>(i)};
        bodies_.push_back(Body{id, spec.side, spec.pose, spec.loadout, spec.state.condition, {}, false});
        check_position(bodies_.back());
        minds_.push_back(Mind{spec.character, spec.state, spec.knowledge, spec.order, ActionProgress{}, {}, -1});
        schedules_.emplace_back();
    }
    inboxes_.resize(count);
    thoughts_.resize(count);
    moves_.resize(count);
    std::stable_sort(setup_.scripted_launches.begin(), setup_.scripted_launches.end(),
                     [](const ScriptedLaunch& a, const ScriptedLaunch& b) { return a.tick < b.tick; });
    std::stable_sort(setup_.scripted_flares.begin(), setup_.scripted_flares.end(),
                     [](const ScriptedFlare& a, const ScriptedFlare& b) { return a.tick < b.tick; });
    nearby_.rebuild(bodies_, settings_.nearby_cell_m);

    parts_.journal->begin(setup_, catalog);
    record();
}

WorldView Battle::world() const { return {bodies_, nearby_, setup_.environment, flares_, shooters_}; }

void Battle::step() {
    if (finished_) throw std::logic_error("бой уже закончен");
    ++clock_.tick;
    deliver_events();
    workers_.for_each(bodies_.size(), [this](std::size_t i) { thoughts_[i] = think(i); });
    accept_thoughts();
    share_path_searches();
    workers_.for_each(bodies_.size(), [this](std::size_t i) {
        if (!moves_[i].acts) return;
        find_neighbours(i);
        moves_[i].result = parts_.actions->advance(action_input(i));
    });
    apply();
    record();
}

void Battle::run_seconds(double seconds) {
    const auto ticks = static_cast<Tick>(std::llround(seconds * settings_.ticks_per_second));
    for (Tick i = 0; i < ticks; ++i) step();
}

void Battle::finish() {
    if (finished_) return;
    finished_ = true;
    parts_.journal->finish();
}

void Battle::deliver_events() {
    for (Inbox& inbox : inboxes_) {
        inbox.own_events.clear();
        inbox.sounds.clear();
    }
    for (const Event& event : events_) {
        if (const auto target = event_target(event.body)) inboxes_.at(target->value).own_events.push_back(event.body);
        if (const auto* sound = std::get_if<Sound>(&event.body)) {
            nearby_.for_each_near(ground(sound->origin), sound->audible_radius_m, [&](FighterId id) {
                if (event.cause == id && !heard_by_its_cause(sound->kind)) return;
                inboxes_[id.value].sounds.push_back(*sound);
            });
        }
    }
}

// Закончил дело: решает, что дальше, не дожидаясь своей очереди. Три ограничения, чтобы не думать каждый шаг:
// об одном законченном деле один раз; не чаще, чем под огнём; быстрая неудача ждёт обычной очереди.
bool Battle::just_finished(const Mind& mind, const Schedule& schedule) const {
    if (mind.activity.phase == ActionPhase::Running) return false;
    if (mind.decided_at < 0) return true;
    if (mind.decided_at > schedule.ended_at) return false;
    if (mind.activity.phase == ActionPhase::Failed &&
        schedule.ended_at - mind.decided_at < settings_.think_under_fire_ticks) {
        return false;
    }
    return clock_.tick - mind.decided_at >= settings_.think_under_fire_ticks;
}

int Battle::think_period(const Schedule& schedule, const Knowledge& knowledge) const {
    if (clock_.tick <= schedule.under_fire_until) return settings_.think_under_fire_ticks;
    if (!knowledge.contacts.empty() || !knowledge.threats.empty()) return settings_.think_contact_ticks;
    return settings_.think_quiet_ticks;
}

Battle::Thought Battle::think(std::size_t index) const {
    const Body& body = bodies_[index];
    const Mind& mind = minds_[index];
    const Inbox& inbox = inboxes_[index];
    const RandomSource random(setup_.seed, clock_.tick);

    Thought thought{mind.knowledge, mind.state, std::nullopt, schedules_[index], false};
    if (body.condition == Condition::Dead) return thought;

    bool sharp = std::any_of(inbox.own_events.begin(), inbox.own_events.end(), is_sharp_danger);
    if (sharp) {
        thought.schedule.under_fire_until =
            clock_.tick + static_cast<Tick>(std::lround(settings_.under_fire_s * static_cast<float>(settings_.ticks_per_second)));
    }

    if (body.condition == Condition::Active) {
        const std::vector<Percept> percepts = parts_.perception->observe(
            {clock_, random.stream(RandomUse::Perception, body.id), world(), body, mind.character, mind.state,
             inbox.own_events, inbox.sounds, &mind.knowledge});
        KnowledgeResult known = parts_.knowledge->update({clock_, random.stream(RandomUse::Knowledge, body.id), body.pose,
                                                          mind.character, mind.state, mind.knowledge, percepts, body.side});
        thought.knowledge = std::move(known.knowledge);
        sharp = sharp || known.sharp_danger;
    }

    thought.state = parts_.state->update({clock_, random.stream(RandomUse::State, body.id), mind.character, mind.state,
                                          thought.knowledge, mind.activity, inbox.own_events, body.side});
    if (thought.state.condition != Condition::Active) return thought;

    const bool on_schedule = clock_.tick >= thought.schedule.next_think;
    if (!on_schedule && !sharp && !just_finished(mind, thought.schedule)) return thought;

    std::vector<CoverSpot> covers;
    if (!thought.knowledge.threats.empty()) {
        covers = parts_.navigation->find_cover(
            {body.pose.position, eye_position(body_shapes_, body.pose), thought.knowledge.familiar, thought.knowledge.threats,
             settings_.cover_search_m, settings_.cover_count});
    }
    std::optional<float> since_shot_s;
    if (thought.schedule.shot_at >= 0) since_shot_s = static_cast<float>(clock_.tick - thought.schedule.shot_at) * clock_.dt();
    thought.decision = parts_.decision->decide({clock_, random.stream(RandomUse::Decision, body.id), body, mind.character,
                                                thought.state, thought.knowledge, mind.order, mind.activity, covers,
                                                RandomSource(setup_.seed, 0).stream(RandomUse::Decision, body.id), since_shot_s});
    thought.sharp = sharp && !on_schedule;
    // Сдвиг на номер бойца: иначе все думали бы в один и тот же шаг, и он был бы самым долгим.
    const Tick period = think_period(thought.schedule, thought.knowledge);
    thought.schedule.next_think = clock_.tick + period - (clock_.tick + static_cast<Tick>(index)) % period;
    return thought;
}

void Battle::accept_thoughts() {
    decisions_.clear();
    for (std::size_t i = 0; i < bodies_.size(); ++i) {
        Body& body = bodies_[i];
        Mind& mind = minds_[i];
        Thought& thought = thoughts_[i];
        moves_[i] = {};
        mind.knowledge = std::move(thought.knowledge);
        mind.state = std::move(thought.state);
        body.condition = mind.state.condition;
        schedules_[i] = thought.schedule;

        body.velocity = {};
        body.fired = false;

        if (body.condition != Condition::Active) {
            // Упал: действия его больше не ведут, поэтому позу меняет цикл.
            body.pose.stance = Stance::Prone;
            body.pose.exposed = false;
            if (mind.activity.phase == ActionPhase::Running) mind.activity.phase = ActionPhase::Interrupted;
            continue;
        }
        std::optional<ActionProgress>& interrupted = moves_[i].interrupted;
        if (thought.decision) {
            ++stats_.decisions;
            if (thought.sharp) ++stats_.sharp_reactions;
            mind.reason = thought.decision->reason;
            mind.decided_at = clock_.tick;
            // keep_current при законченном деле: продолжать нечего, боец ждёт следующей очереди.
            if (!thought.decision->keep_current) {
                if (mind.activity.phase == ActionPhase::Running) {
                    interrupted = std::move(mind.activity);
                    interrupted->phase = ActionPhase::Interrupted;
                }
                mind.activity = ActionProgress{thought.decision->action, ActionPhase::Running, 0.0f, {}, 0};
            }
            decisions_.push_back({body.id, std::move(*thought.decision)});
        }
        moves_[i].acts = mind.activity.phase == ActionPhase::Running;
    }
}

ActionInput Battle::action_input(std::size_t index) const {
    const Body& body = bodies_[index];
    const Mind& mind = minds_[index];
    const Move& move = moves_[index];
    return {clock_,
            RandomSource(setup_.seed, clock_.tick).stream(RandomUse::Actions, body.id),
            body,
            mind.character,
            mind.state,
            mind.activity,
            move.interrupted ? &*move.interrupted : nullptr,
            move.may_find_path,
            move.neighbours};
}

void Battle::find_neighbours(std::size_t index) {
    const Vec2 here = ground(bodies_[index].pose.position);
    nearby_.for_each_near(here, neighbour_reach_m, [&](FighterId id) {
        const Body& body = bodies_[id.value];
        if (id.value != index) moves_[index].neighbours.push_back({id, body.pose, body.condition});
    });
}

// Сначала те, кто без пути стоит, среди них кто дольше занят делом, затем по номеру. Время поиска сюда не входит,
// иначе бой зависел бы от скорости компьютера.
void Battle::share_path_searches() {
    struct Waiting {
        PathNeed need;
        float elapsed_s;
        std::size_t index;
    };
    std::vector<Waiting> waiting;
    for (std::size_t i = 0; i < moves_.size(); ++i) {
        if (!moves_[i].acts) continue;
        const PathNeed need = parts_.actions->path_need(action_input(i));
        if (need == PathNeed::None) continue;
        // Ждал путь и заново решил идти: в конец очереди не отправляем.
        const auto& before = moves_[i].interrupted;
        const bool kept_waiting = before && before->action.kind == ActionKind::MoveTo && before->route.empty();
        waiting.push_back({need, kept_waiting ? before->elapsed_s : minds_[i].activity.elapsed_s, i});
    }
    if (waiting.size() <= settings_.path_searches_per_tick) return;
    std::sort(waiting.begin(), waiting.end(), [](const Waiting& a, const Waiting& b) {
        if (a.need != b.need) return a.need > b.need;
        return a.elapsed_s != b.elapsed_s ? a.elapsed_s > b.elapsed_s : a.index < b.index;
    });
    for (std::size_t i = settings_.path_searches_per_tick; i < waiting.size(); ++i) moves_[waiting[i].index].may_find_path = false;
}

void Battle::apply() {
    const RandomSource random(setup_.seed, clock_.tick);
    events_.clear();
    std::vector<Launch> launches;

    for (std::size_t i = 0; i < bodies_.size(); ++i) {
        if (!moves_[i].acts) continue;
        Body& body = bodies_[i];
        Mind& mind = minds_[i];
        ActionResult& result = moves_[i].result;
        body.velocity = (result.pose.position - body.pose.position) * static_cast<float>(settings_.ticks_per_second);
        body.pose = result.pose;
        body.loadout = result.loadout;
        check_position(body);
        mind.activity = std::move(result.progress);
        if (mind.activity.phase != ActionPhase::Running) schedules_[i].ended_at = clock_.tick;
        if (!result.launches.empty() && mind.activity.action.kind == ActionKind::Shoot) schedules_[i].shot_at = clock_.tick;
        for (Launch& launch : result.launches) {
            launch.shooter = body.id;
            launches.push_back(launch);
        }
        for (EventBody& event : result.events) events_.push_back({body.id, std::move(event)});
    }

    for (; next_scripted_ < setup_.scripted_launches.size(); ++next_scripted_) {
        const ScriptedLaunch& scripted = setup_.scripted_launches[next_scripted_];
        if (scripted.tick > clock_.tick) break;
        launches.push_back(scripted.launch);
    }

    for (; next_flare_ < setup_.scripted_flares.size(); ++next_flare_) {
        const ScriptedFlare& scripted = setup_.scripted_flares[next_flare_];
        if (scripted.tick > clock_.tick) break;
        events_.push_back({std::nullopt, FlareLit{scripted.type, scripted.position}});
    }
    flares_ = burning_flares(setup_.scripted_flares, flare_types_, clock_);

    nearby_.rebuild(bodies_, settings_.nearby_cell_m);
    BallisticsResult flight = parts_.ballistics->advance({clock_, random, world(), projectiles_, launches});
    projectiles_ = std::move(flight.projectiles);
    for (Event& event : flight.events) events_.push_back(std::move(event));
    for (const Event& event : events_) {
        if (event.cause && std::holds_alternative<ShotFired>(event.body)) bodies_.at(event.cause->value).fired = true;
    }
    shooters_.clear();
    for (const Body& body : bodies_) {
        if (body.fired) shooters_.push_back(body.id);
    }
}

void Battle::record() {
    parts_.journal->record({clock_, bodies_, minds_, projectiles_.flying, events_, decisions_});
}

std::uint64_t Battle::digest() const {
    Digest d;
    d.all(clock_.tick, bodies_, minds_, projectiles_, events_, decisions_);
    for (const Schedule& s : schedules_) d.all(s.next_think, s.under_fire_until, s.ended_at, s.shot_at);
    return d.value();
}

}  // namespace callsign
