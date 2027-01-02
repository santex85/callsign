#include "callsign/loop/battle.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <utility>

#include "callsign/contracts/body_shape.hpp"
#include "callsign/contracts/digest.hpp"
#include "turns.hpp"

namespace callsign {
namespace {

void require(bool ok, const std::string& message) {
    if (!ok) throw std::invalid_argument(message);
}

void check_settings(const LoopSettings& s) {
    require(s.ticks_per_second > 0, "ticks_per_second должно быть больше нуля");
    require(s.think_under_fire_ticks > 0 && s.think_contact_ticks > 0 && s.think_quiet_ticks > 0 && s.command_ticks > 0,
            "частота решений должна быть больше нуля");
    require(s.nearby_cell_m > 0.0f, "nearby_cell_m должно быть больше нуля");
    require(s.cover_keep_ticks >= 0 && s.cover_max_age_ticks >= s.cover_keep_ticks,
            "предельный возраст списка укрытий не может быть меньше обычного");
    require(s.cover_moved_m >= 0.0f && s.cover_same_place_m >= 0.0f, "расстояния для укрытий не могут быть меньше нуля");
    require(s.cover_moved_m <= s.cover_same_place_m, "cover_moved_m не может быть больше cover_same_place_m");
    require(s.cover_near_m >= 0.0f && s.cover_exact_rad >= 0.0f, "cover_near_m и cover_exact_rad не могут быть меньше нуля");
    require(s.cover_searches_per_tick > 0 && s.cover_wait_ticks > 0, "поисков укрытий за шаг и шагов ожидания должно быть больше нуля");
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

// Номер отделения каждого бойца. Пусто: он сам по себе.
std::vector<std::optional<std::size_t>> squads_by_fighter(const BattleSetup& setup) {
    std::vector<std::optional<std::size_t>> result(setup.fighters.size());
    for (std::size_t squad = 0; squad < setup.squads.size(); ++squad) {
        const std::vector<FighterId>& members = setup.squads[squad].members;
        require(!members.empty(), "в отделении никого нет");
        for (const FighterId id : members) {
            require(id.value < result.size(), "в отделении боец, которого нет в бою");
            require(!result[id.value], "боец записан в отделение дважды");
            require(setup.fighters[id.value].side == setup.fighters[members.front().value].side, "в отделении бойцы разных сторон");
            result[id.value] = squad;
        }
    }
    return result;
}

// Приказывают и докладывают только своему отделению.
void check_target(FighterId target, const SquadSpec& squad, const std::string& what) {
    if (std::ranges::find(squad.members, target) == squad.members.end()) {
        throw std::logic_error(what + " бойцу " + std::to_string(target.value) + ", а он не из этого отделения");
    }
}

void check_report(const ReportGiven& given, FighterId speaker, const SquadSpec& squad) {
    check_target(given.target, squad, "доклад");
    if (given.speaker != speaker || given.target == speaker) throw std::logic_error("докладывают от своего имени и не себе");
    if (!is_finite(given.place) || !std::isfinite(given.place_error_m) || !std::isfinite(given.confidence) ||
        (given.moved_from && !is_finite(*given.moved_from))) {
        throw std::logic_error("в докладе бойцу " + std::to_string(given.target.value) + " не число");
    }
}

void check_order(const OrderGiven& given, const SquadSpec& squad) {
    const std::string target = std::to_string(given.target.value);
    check_target(given.target, squad, "приказ");
    if (!is_finite(given.order.place) || !std::isfinite(given.order.radius_m)) throw std::logic_error("место в приказе бойцу " + target + " не число");
}

WeaponId weapon_named(const Catalog& catalog, const std::string& name) {
    const auto found = std::ranges::find(catalog.weapons, name, &WeaponType::name);
    require(found != catalog.weapons.end() && found->kind == WeaponKind::Grenade, "на растяжке должна быть граната из каталога, а стоит: " + name);
    return {static_cast<std::uint32_t>(found - catalog.weapons.begin())};
}

// Пересекаются ли два отрезка на земле.
bool are_crossing(Vec2 a, Vec2 b, Vec2 c, Vec2 d) {
    const auto side = [](Vec2 from, Vec2 to, Vec2 p) { return (to.x - from.x) * (p.y - from.y) - (to.y - from.y) * (p.x - from.x); };
    return side(a, b, c) * side(a, b, d) < 0.0f && side(c, d, a) * side(c, d, b) < 0.0f;
}

void check_position(const Body& body) {
    if (!is_finite(body.pose.position)) {
        throw std::logic_error("у бойца " + std::to_string(body.id.value) + " положение не число");
    }
}

// Номер той же угрозы среди прежних: того же вида и в пределах прежней ошибки направления, ближайшая из подходящих.
// Пусто, если такой не было: укрытие искали не от неё, и обещать, что оно спасёт, нельзя.
std::optional<std::uint32_t> same_threat(std::span<const Threat> earlier, const Threat& now) {
    constexpr float rounding_rad = 0.001f;  // направление известно точно, но посчитано чуть иначе
    std::optional<std::uint32_t> best;
    float closest = 0.0f;
    for (std::uint32_t i = 0; i < earlier.size(); ++i) {
        const Threat& before = earlier[i];
        if (before.type != now.type) continue;
        // Длина разности единичных векторов: при малых углах это и есть угол, а acos здесь теряет точность.
        const float angle = 2.0f * std::asin(std::min(1.0f, 0.5f * length(now.direction - before.direction)));
        if (angle <= before.direction_error_rad + rounding_rad && (!best || angle < closest)) best = i, closest = angle;
    }
    return best;
}

// Ото всех ли нынешних угроз искали укрытие в прошлый раз.
bool all_known(std::span<const Threat> earlier, std::span<const Threat> now) {
    return std::ranges::all_of(now, [&](const Threat& threat) {
        // Мину под ногами обходят, укрытие ни при чём.
        return std::ranges::find(threat.saved_by, Protection::GoAround) != threat.saved_by.end() || same_threat(earlier, threat);
    });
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
    squad_of_ = squads_by_fighter(setup_);
    require(setup_.squads.empty() || parts_.squad, "в бою есть отделения, а часть, которая ими командует, не подключена");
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
        cover_memory_.emplace_back();
        blocked_shots_.emplace_back();
    }
    inboxes_.resize(count);
    thoughts_.resize(count);
    plans_.resize(count);
    voice_at_.resize(count, -1);
    heard_.resize(count);
    moves_.resize(count);
    std::stable_sort(setup_.scripted_launches.begin(), setup_.scripted_launches.end(),
                     [](const ScriptedLaunch& a, const ScriptedLaunch& b) { return a.tick < b.tick; });
    std::stable_sort(setup_.scripted_flares.begin(), setup_.scripted_flares.end(),
                     [](const ScriptedFlare& a, const ScriptedFlare& b) { return a.tick < b.tick; });
    nearby_.rebuild(bodies_, settings_.nearby_cell_m);
    armed_ = setup_.map.tripwires;
    if (!armed_.empty()) charge_ = weapon_named(catalog, setup_.map.tripwire_charge);

    parts_.journal->begin(setup_, catalog);
    record();
}

WorldView Battle::world() const { return {bodies_, nearby_, setup_.environment, flares_, shooters_, armed_}; }

void Battle::step() {
    if (finished_) throw std::logic_error("бой уже закончен");
    ++clock_.tick;
    deliver_events();
    take_orders();
    workers_.for_each(bodies_.size(), [this](std::size_t i) { thoughts_[i] = notice(i); });
    share_cover_searches();
    workers_.for_each_single(deciding_.size(), [this](std::size_t i) { decide(deciding_[i]); });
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

void Battle::ask(const PlayerAsked& wish) {
    require(wish.target.value < squad_of_.size() && squad_of_[wish.target.value], "этот боец ни в одном отделении, приказ ему передать некому");
    require(wish.kind <= OrderKind::Withdraw && wish.kind != OrderKind::Scout && wish.risk <= RiskLimit::AtAnyCost, "такого приказа нет");
    require(is_finite(wish.place) && parts_.terrain->contains(ground(wish.place)), "место приказа за краем карты");
    asked_.push_back(wish);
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
    std::vector<const Event*> sounds;
    for (const Event& event : events_) {
        if (const auto* given = std::get_if<OrderGiven>(&event.body)) {
            hear_order(*given, *event.cause);
            continue;
        }
        if (const auto* given = std::get_if<ReportGiven>(&event.body)) {
            if (hears(given->target, given->from, given->audible_radius_m)) inboxes_[given->target.value].own_events.push_back(*given);
            continue;
        }
        if (const auto target = event_target(event.body)) inboxes_.at(target->value).own_events.push_back(event.body);
        if (std::holds_alternative<Sound>(event.body)) sounds.push_back(&event);
    }
    if (sounds.empty()) return;
    // После залпа каждый слышит сотни звуков сразу. Поэтому каждый собирает свои сам, в порядке событий.
    workers_.for_each(bodies_.size(), [&](std::size_t i) {
        const Vec2 ear = ground(bodies_[i].pose.position);
        for (const Event* event : sounds) {
            const Sound& sound = std::get<Sound>(event->body);
            const Vec2 origin = ground(sound.origin);
            const float dx = ear.x - origin.x, dy = ear.y - origin.y, radius_m = sound.audible_radius_m;
            if (!(radius_m >= 0.0f) || !(dx * dx + dy * dy <= radius_m * radius_m)) continue;
            if (event->cause == bodies_[i].id && !heard_by_its_cause(sound.kind)) continue;
            inboxes_[i].sounds.push_back(sound);
        }
    });
}

// Разобрал ли слова.
bool Battle::hears(FighterId listener, Vec3 from, float radius_m) const {
    const Body& body = bodies_.at(listener.value);
    return body.condition == Condition::Active && length(body.pose.position - from) <= radius_m;
}

// Не услышал: остаётся с прежним приказом и о новом не знает.
void Battle::hear_order(const OrderGiven& given, FighterId from) {
    // Команду слышат все рядом, хотя сказана она одному: так отделение знает замысел, и есть кому заменить командира.
    const std::size_t speaker = from.value;
    for (const FighterId id : setup_.squads[*squad_of_[speaker]].members) {
        if (id.value == speaker || !hears(id, given.from, given.audible_radius_m)) continue;
        voice_at_[id.value] = clock_.tick;
        Spoken own = std::move(plans_[id.value].spoken);
        plans_[id.value] = plans_[speaker];
        plans_[id.value].spoken = std::move(own);
    }
    const std::size_t index = given.target.value;
    if (!hears(given.target, given.from, given.audible_radius_m)) return;
    const float heed_s = parts_.state->heed_s(parts_.state->now(minds_[index].character, minds_[index].state), minds_[index].state);
    const Tick due = clock_.tick + static_cast<Tick>(heed_s * static_cast<float>(clock_.ticks_per_second));
    std::optional<HeardOrder>& heard = heard_[index];
    heard = HeardOrder{given.order, heard ? std::min(heard->due, due) : due};  // уже собирался: новые слова его не задержат
    inboxes_[index].own_events.push_back(given);
}

// Кто за услышанный приказ взялся на этом шаге. И что к этому шагу велел игрок.
void Battle::take_orders() {
    took_order_.assign(bodies_.size(), 0);
    for (std::size_t i = 0; i < heard_.size(); ++i) {
        if (!heard_[i] || heard_[i]->due > clock_.tick) continue;
        minds_[i].order = heard_[i]->order;
        heard_[i].reset();
        took_order_[i] = 1;
    }
    if (!asked_.empty()) standing_.resize(bodies_.size());
    for (const PlayerAsked& wish : asked_) standing_[wish.target.value] = {wish, clock_.tick};
}

std::vector<StandingAsk> Battle::asked_of(std::size_t squad) const {
    std::vector<StandingAsk> asked;
    if (standing_.empty()) return asked;
    for (const FighterId id : setup_.squads[squad].members) asked.push_back(standing_[id.value]);
    return asked;
}

// Что сказали командир и бойцы, и каким стал план каждого.
void Battle::take_words(std::size_t index) {
    for (const LivedThrough& moment : thoughts_[index].moments) events_.push_back({bodies_[index].id, moment});
    std::optional<CommandResult>& command = thoughts_[index].command;
    if (!command) return;
    notice_turns(index, command->plan);
    plans_[index] = std::move(command->plan);
    for (const OrderGiven& given : command->orders) {
        check_order(given, setup_.squads[*squad_of_[index]]);
        events_.push_back({bodies_[index].id, given});
    }
    for (const ReportGiven& given : command->reports) {
        check_report(given, bodies_[index].id, setup_.squads[*squad_of_[index]]);
        events_.push_back({bodies_[index].id, given});
    }
}

// Что переменилось в бою отделения по мнению того, кто командует. Об этом узнают все, кто в строю.
void Battle::notice_turns(std::size_t index, const SquadPlan& next) {
    const SquadPlan& before = plans_[index];
    const SquadSpec& squad = setup_.squads[*squad_of_[index]];
    const auto tell = [&](MomentKind kind, auto&& concerns) {
        for (std::size_t i = 0; i < squad.members.size(); ++i) {
            const FighterId id = squad.members[i];
            if (bodies_[id.value].condition == Condition::Active && (id == bodies_[index].id || concerns(i))) events_.push_back({bodies_[index].id, LivedThrough{id, kind}});
        }
    };
    const auto all = [](std::size_t) { return true; };
    const auto went = [&](std::size_t i) { return i < before.half.size() && before.half[i] != 0; };
    const auto came = [&](std::size_t i) {  // дошёл, куда велел игрок
        return i < next.asked.size() && next.asked[i].there >= 0 && (i >= before.asked.size() || before.asked[i].there < 0) && next.asked[i].order.kind != OrderKind::Cover;
    };
    if (std::ranges::any_of(next.asked, [&](const AskedOrder& a) { return came(static_cast<std::size_t>(&a - next.asked.data())); })) tell(MomentKind::BoundWorked, came);
    const bool gave_up = std::ranges::count(next.failed, 1) > std::ranges::count(before.failed, 1) && !next.mined;
    if (next.leg > before.leg && next.way == before.way && next.breach.has_value() == before.breach.has_value()) tell(MomentKind::BoundWorked, went);
    if (gave_up || (next.leaving && !before.leaving)) tell(MomentKind::WayFailed, all);
    if (next.breach && !before.breach) tell(MomentKind::EnemyBrokeIn, all);
    const bool beat_off = before.pressed_at >= 0 && next.pressed_at < 0 && !next.leaving;
    const bool took = squad.task.kind == OrderKind::Take && next.phase == SquadPhase::Settled && before.phase != SquadPhase::Settled && !before.leaving;
    if (beat_off || took) tell(MomentKind::TookPlace, all);
}

// Чьё падение он сейчас заметил или о чьём услышал.
void Battle::notice_fallen(std::size_t index, Thought& thought) const {
    const Body& body = bodies_[index];
    const auto was_up = [&](FighterId id) {
        const auto& before = minds_[index].knowledge.contacts;
        const auto found = std::ranges::find_if(before, [&](const Contact& c) { return c.subject == id; });
        return found == before.end() || !found->condition || *found->condition == Condition::Active;
    };
    const auto senior = [&]() -> std::optional<FighterId> {
        if (!squad_of_[index]) return std::nullopt;
        for (const FighterId id : setup_.squads[*squad_of_[index]].members) {
            if (id == body.id || was_up(id)) return id;
        }
        return std::nullopt;
    };
    for (const Contact& c : thought.knowledge.contacts) {
        if (!c.subject || !c.side || !c.condition || *c.condition == Condition::Active || !was_up(*c.subject)) continue;
        const MomentKind kind = *c.side != body.side ? MomentKind::EnemyFell : c.subject == senior() ? MomentKind::CommanderFell : MomentKind::FriendFell;
        thought.moments.push_back({body.id, kind, c.subject});
    }
}

// Последний знак, который подали другие отделения той же стороны.
Signal Battle::signal_for(std::size_t index) const {
    Signal last = Signal::None;
    for (const SquadPlan* plan : friends_of(index)) last = std::max(last, plan->signal);
    return last;
}

// Планы других отделений той же стороны, какими их знает старший из тех, кто в строю.
std::vector<const SquadPlan*> Battle::friends_of(std::size_t index) const {
    std::vector<const SquadPlan*> plans;
    for (std::size_t squad = 0; squad < setup_.squads.size(); ++squad) {
        const std::vector<FighterId>& members = setup_.squads[squad].members;
        if (squad == *squad_of_[index] || members.empty() || bodies_[members.front().value].side != bodies_[index].side) continue;
        const auto senior = std::ranges::find_if(members, [&](FighterId id) { return bodies_[id.value].condition == Condition::Active; });
        if (senior != members.end()) plans.push_back(&plans_[senior->value]);
    }
    return plans;
}

std::optional<CommandResult> Battle::command(std::size_t index, const Thought& thought) const {
    // Сдвиг на номер отделения, чтобы командиры думали вразнобой: отделения стоят подряд, и номера командиров кратны восьми.
    if (!squad_of_[index] || (clock_.tick + static_cast<Tick>(*squad_of_[index])) % settings_.command_ticks != 0) return std::nullopt;
    const Body& body = bodies_[index];
    const Tick shot_at = thought.schedule.shot_at;
    const auto since_shot_s = shot_at < 0 ? std::nullopt : std::optional(static_cast<float>(clock_.tick - shot_at) * clock_.dt());
    return parts_.squad->command({clock_, RandomSource(setup_.seed, clock_.tick).stream(RandomUse::Squad, body.id), body,
                                  thought.character, thought.state, thought.knowledge, setup_.squads[*squad_of_[index]], plans_[index], voice_at_[index], signal_for(index),
                                  since_shot_s, setup_.squads[*squad_of_[index]].radio ? friends_of(index) : std::vector<const SquadPlan*>{}, &minds_[index].character, asked_of(*squad_of_[index])});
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

// Заметил, вспомнил, испугался и понял, пора ли решать. Само решение позже, в decide.
Battle::Thought Battle::notice(std::size_t index) const {
    const Body& body = bodies_[index];
    const Mind& mind = minds_[index];
    const Inbox& inbox = inboxes_[index];
    const RandomSource random(setup_.seed, clock_.tick);

    Thought thought;
    thought.knowledge = mind.knowledge;
    thought.state = mind.state;
    thought.character = parts_.state->now(mind.character, mind.state);
    thought.schedule = schedules_[index];
    if (body.condition == Condition::Dead) return thought;

    bool sharp = std::any_of(inbox.own_events.begin(), inbox.own_events.end(), is_sharp_danger);
    thought.under_fire = sharp || cover_memory_[index].under_fire;
    if (sharp) {
        thought.schedule.under_fire_until =
            clock_.tick + static_cast<Tick>(std::lround(settings_.under_fire_s * static_cast<float>(settings_.ticks_per_second)));
    }

    if (body.condition == Condition::Active) {
        const std::vector<Percept> percepts = parts_.perception->observe(
            {clock_, random.stream(RandomUse::Perception, body.id), world(), body, thought.character, mind.state,
             inbox.own_events, inbox.sounds, &mind.knowledge});
        KnowledgeResult known = parts_.knowledge->update({clock_, random.stream(RandomUse::Knowledge, body.id), body.pose,
                                                          thought.character, mind.state, mind.knowledge, percepts, body.side});
        thought.knowledge = std::move(known.knowledge);
        sharp = sharp || known.sharp_danger;
        notice_fallen(index, thought);
    }

    thought.state = parts_.state->update({clock_, random.stream(RandomUse::State, body.id), thought.character, mind.state,
                                          thought.knowledge, mind.activity, inbox.own_events, body.side});
    if (thought.state.condition != Condition::Active) return thought;

    thought.command = command(index, thought);
    const bool on_schedule = clock_.tick >= thought.schedule.next_think;
    thought.decides = on_schedule || sharp || took_order_[index] || just_finished(mind, thought.schedule);
    thought.sharp = sharp;
    thought.need = cover_need(cover_memory_[index], thought, body.pose.position);
    return thought;
}

Battle::CoverNeed Battle::cover_need(const CoverMemory& memory, const Thought& thought, Vec3 position) const {
    if (thought.knowledge.threats.empty()) return CoverNeed::None;
    if (memory.urgent_since >= 0) return CoverNeed::Urgent;
    if (!thought.decides) return CoverNeed::None;
    if (thought.sharp || memory.searched_at < 0) return CoverNeed::Urgent;
    const Tick age = clock_.tick - memory.searched_at;
    if (age >= settings_.cover_max_age_ticks) return CoverNeed::Urgent;
    // Появилась угроза, от которой укрытие не искали.
    if (!all_known(memory.threats, thought.knowledge.threats)) return CoverNeed::Urgent;
    const bool moved = length(position - memory.from) > settings_.cover_moved_m;
    return moved || age >= settings_.cover_keep_ticks ? CoverNeed::Fresher : CoverNeed::None;
}

// Раздаёт поиски этого шага в одном потоке, поэтому от числа потоков ответ не зависит.
void Battle::share_cover_searches() {
    const RandomSource random(setup_.seed, clock_.tick);
    std::vector<Turn> turns;
    std::vector<std::size_t> due(static_cast<std::size_t>(settings_.cover_wait_ticks) + 1);  // скольким срочным осталось ждать столько шагов
    for (std::size_t i = 0; i < thoughts_.size(); ++i) {
        const Thought& thought = thoughts_[i];
        if (thought.need == CoverNeed::None) continue;
        const Tick since = cover_memory_[i].urgent_since;
        const Tick waited = since >= 0 ? clock_.tick - since : 0;
        Turn turn;
        turn.index = i;
        turn.must = waited >= settings_.cover_wait_ticks;
        // Сначала под огнём, потом те, кто прождал полсрока, потом остальные срочные. Обновить список можно и позже.
        // Полсрока, а не весь, и дальше по порядку, а не по опасности: иначе срок у всех обойдённых вышел бы в один шаг.
        const bool long_wait = 2 * waited >= settings_.cover_wait_ticks;
        turn.rank = thought.under_fire ? 0 : long_wait ? 1 : thought.need == CoverNeed::Urgent ? 2 : 3;
        if (turn.rank != 1) {
            for (const Threat& threat : thought.knowledge.threats) turn.weight = std::max(turn.weight, threat.danger * threat.confidence);
        }
        turn.waited = static_cast<float>(waited);
        turn.lot = random.stream(RandomUse::Turn, bodies_[i].id).unit();
        turns.push_back(turn);
        if (thought.need == CoverNeed::Urgent) ++due[static_cast<std::size_t>(std::max<Tick>(0, settings_.cover_wait_ticks - waited))];
    }
    // Очередь длиннее обычного расходится ровно, а не разом, когда у всех выйдет срок.
    std::size_t room = settings_.cover_searches_per_tick, before = 0;
    for (std::size_t left = 0; left < due.size(); ++left) {
        before += due[left];
        room = std::max(room, (before + left) / (left + 1));
    }
    deciding_ = take_turns(std::move(turns), room);
    // Второй, ближний поиск идёт в тот же предел шага: в залпе без него обойдутся до следующего списка.
    std::size_t spare = settings_.cover_searches_per_tick - std::min<std::size_t>(settings_.cover_searches_per_tick, deciding_.size());
    for (const std::size_t i : deciding_) {
        thoughts_[i].search = true;
        if (spare > 0) --spare, thoughts_[i].search_near = true;
        const Tick since = cover_memory_[i].urgent_since;
        if (since >= 0) stats_.longest_cover_wait = std::max(stats_.longest_cover_wait, clock_.tick - since);
    }
    stats_.cover_searches += deciding_.size();
    stats_.most_cover_searches = std::max(stats_.most_cover_searches, static_cast<std::uint32_t>(deciding_.size()));
    for (std::size_t i = 0; i < thoughts_.size(); ++i) {
        if (thoughts_[i].search) continue;
        stats_.cover_delayed += thoughts_[i].need == CoverNeed::Urgent && cover_memory_[i].urgent_since < 0;
        if (!thoughts_[i].decides) continue;
        deciding_.push_back(i);
        stats_.cover_reused += !thoughts_[i].knowledge.threats.empty() && cover_memory_[i].searched_at >= 0;
    }
}

// Прежний список, каким он виден сейчас: номера угроз нынешние, поправлено, где боец и сколько ему бежать.
std::vector<CoverSpot> Battle::remembered_covers(const CoverMemory& memory, Vec3 position, std::span<const Threat> threats) const {
    std::vector<CoverSpot> covers = memory.spots;
    std::vector<std::optional<std::uint32_t>> earlier;  // которой из прежних угроз была каждая нынешняя
    for (const Threat& threat : threats) earlier.push_back(same_threat(memory.threats, threat));
    for (CoverSpot& spot : covers) {
        std::vector<std::uint32_t> saves_from;
        for (std::uint32_t i = 0; i < earlier.size(); ++i) {
            if (earlier[i] && std::ranges::find(spot.saves_from, *earlier[i]) != spot.saves_from.end()) saves_from.push_back(i);
        }
        spot.saves_from = std::move(saves_from);
    }
    if (!all_known(memory.threats, threats)) {
        // Поиск от новой угрозы ещё ждёт очереди. Заслон проверяли с других сторон, обещать его от неё нельзя.
        // Окоп и крыша закрывают почти со всех сторон, они остаются.
        for (CoverSpot& spot : covers) {
            std::erase_if(spot.gives, [](Protection p) { return p == Protection::Parapet || p == Protection::Concealment; });
        }
    }
    const float moved = length(position - memory.from);
    if (moved <= 0.0f) return covers;
    for (CoverSpot& spot : covers) {
        const float straight = length(spot.position - position);
        spot.is_current = straight <= settings_.cover_same_place_m;
        // Короче прямой не бывает, а сам он сдвинулся только на moved.
        spot.path_length_m = spot.is_current ? 0.0f : std::max(straight, spot.path_length_m - moved);
    }
    return covers;
}

// Места, закрытые от всех угроз. Если они далеко, то и ближнее, закрытое только от угроз с точной стороны:
// из-за одного неясного звука сбоку окоп в двух шагах не перестаёт быть укрытием.
std::vector<CoverSpot> Battle::find_covers(const Pose& pose, const Knowledge& knowledge, bool near) const {
    CoverQuery query{pose.position, eye_position(body_shapes_, pose), knowledge.familiar, knowledge.threats,
                     settings_.cover_search_m, settings_.cover_count};
    std::vector<CoverSpot> found = parts_.navigation->find_cover(query);
    if (!near) return found;
    std::vector<Threat> exact;
    std::vector<std::uint32_t> number;  // которой угрозой из knowledge была каждая из exact
    for (std::uint32_t i = 0; i < knowledge.threats.size(); ++i) {
        if (knowledge.threats[i].direction_error_rad > settings_.cover_exact_rad) continue;
        exact.push_back(knowledge.threats[i]);
        number.push_back(i);
    }
    if (exact.empty() || exact.size() == knowledge.threats.size()) return found;

    query.threats = exact;
    query.max_distance_m = settings_.cover_near_m;
    for (const CoverSpot& spot : found) query.max_distance_m = std::min(query.max_distance_m, spot.path_length_m);
    if (query.max_distance_m <= 0.0f) return found;
    for (CoverSpot& spot : parts_.navigation->find_cover(query)) {
        for (std::uint32_t& threat : spot.saves_from) threat = number[threat];
        found.push_back(std::move(spot));
    }
    return found;
}

void Battle::decide(std::size_t index) {
    const Body& body = bodies_[index];
    const Mind& mind = minds_[index];
    const CoverMemory& memory = cover_memory_[index];
    Thought& thought = thoughts_[index];
    const RandomSource random(setup_.seed, clock_.tick);

    std::vector<CoverSpot> remembered;
    if (thought.search) {
        thought.found = find_covers(body.pose, thought.knowledge, thought.search_near);
    } else if (!thought.knowledge.threats.empty() && memory.searched_at >= 0) {
        remembered = remembered_covers(memory, body.pose.position, thought.knowledge.threats);
    }
    std::optional<float> since_shot_s;
    if (thought.schedule.shot_at >= 0) since_shot_s = static_cast<float>(clock_.tick - thought.schedule.shot_at) * clock_.dt();
    const BlockedShots& blocked = blocked_shots_[index];
    std::span<const Vec3> blocked_here;
    if (length(body.pose.position - blocked.from) <= settings_.cover_same_place_m) blocked_here = blocked.targets;
    thought.decision = parts_.decision->decide({clock_, random.stream(RandomUse::Decision, body.id), body, thought.character,
                                                thought.state, thought.knowledge, mind.order, mind.activity,
                                                thought.search ? thought.found : remembered,
                                                RandomSource(setup_.seed, 0).stream(RandomUse::Decision, body.id), since_shot_s, blocked_here, plans_[index].keep_clear});
    thought.sharp = thought.sharp && clock_.tick < thought.schedule.next_think;
    // Сдвиг на номер бойца: иначе все думали бы в один и тот же шаг, и он был бы самым долгим.
    const Tick period = think_period(thought.schedule, thought.knowledge);
    thought.schedule.next_think = clock_.tick + period - (clock_.tick + static_cast<Tick>(index)) % period;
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
        CoverMemory& memory = cover_memory_[i];
        if (thought.search) {
            memory = {std::move(thought.found), mind.knowledge.threats, body.pose.position, clock_.tick, -1, false};
        } else if (mind.knowledge.threats.empty() || mind.state.condition != Condition::Active) {
            memory = {};  // новая угроза придёт с другой стороны, прежний список ей не ответ
        } else if (thought.need == CoverNeed::Urgent) {
            if (memory.urgent_since < 0) memory.urgent_since = clock_.tick;
            memory.under_fire = thought.under_fire;
        }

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
            thoughts_[index].character,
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

// Сначала те, кто без пути стоит, среди них кто дольше занят делом. Время поиска сюда не входит,
// иначе бой зависел бы от скорости компьютера. При равенстве стороны чередуются: бойцы одной стороны стоят подряд,
// и по одному лишь номеру она всегда трогалась бы первой.
void Battle::share_path_searches() {
    std::vector<Turn> turns;
    std::array<int, 2> of_side{};
    for (std::size_t i = 0; i < moves_.size(); ++i) {
        if (!moves_[i].acts) continue;
        const PathNeed need = parts_.actions->path_need(action_input(i));
        if (need == PathNeed::None) continue;
        // Ждал путь и заново решил идти: в конец очереди не отправляем.
        const auto& before = moves_[i].interrupted;
        const bool kept_waiting = before && before->action.kind == ActionKind::MoveTo && before->route.empty();
        Turn turn;
        turn.index = i;
        turn.rank = need == PathNeed::Now ? 0 : 1;
        turn.waited = kept_waiting ? before->elapsed_s : minds_[i].activity.elapsed_s;
        turn.lot = static_cast<float>(of_side.at(static_cast<std::size_t>(bodies_[i].side))++);
        turns.push_back(turn);
        moves_[i].may_find_path = false;
    }
    for (const std::size_t i : take_turns(std::move(turns), settings_.path_searches_per_tick)) moves_[i].may_find_path = true;
}

void Battle::apply() {
    const RandomSource random(setup_.seed, clock_.tick);
    events_.clear();
    for (const PlayerAsked& wish : asked_) events_.push_back({std::nullopt, wish});
    asked_.clear();
    std::vector<Launch> launches;

    for (std::size_t i = 0; i < bodies_.size(); ++i) {
        take_words(i);
        if (!moves_[i].acts) continue;
        Body& body = bodies_[i];
        Mind& mind = minds_[i];
        ActionResult& result = moves_[i].result;
        const Vec3 before = body.pose.position;
        body.velocity = (result.pose.position - body.pose.position) * static_cast<float>(settings_.ticks_per_second);
        body.pose = result.pose;
        body.loadout = result.loadout;
        check_position(body);
        trip_wires(i, before, launches);
        mind.activity = std::move(result.progress);
        if (mind.activity.phase != ActionPhase::Running) schedules_[i].ended_at = clock_.tick;
        if (!result.launches.empty() && mind.activity.action.kind == ActionKind::Shoot) schedules_[i].shot_at = clock_.tick;
        if (mind.activity.phase == ActionPhase::Failed && mind.activity.action.kind == ActionKind::Shoot) {
            BlockedShots& blocked = blocked_shots_[i];
            if (length(body.pose.position - blocked.from) > settings_.cover_same_place_m) blocked.targets.clear();
            if (blocked.targets.empty()) blocked.from = body.pose.position;
            blocked.targets.push_back(mind.activity.action.target);
        }
        for (Launch& launch : result.launches) {
            launch.shooter = body.id;
            launches.push_back(launch);
        }
        for (const EventBody& event : result.events) events_.push_back({body.id, event});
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
    for (const Event& event : flight.events) events_.push_back(event);
    for (const Event& event : events_) {
        if (event.cause && std::holds_alternative<ShotFired>(event.body)) bodies_.at(event.cause->value).fired = true;
    }
    shooters_.clear();
    for (const Body& body : bodies_) {
        if (body.fired) shooters_.push_back(body.id);
    }
}

// О какой растяжке боец знает, через ту перешагивает. Незнакомая срабатывает: граната остаётся на месте, горит запал.
void Battle::trip_wires(std::size_t index, Vec3 before, std::vector<Launch>& launches) {
    const Vec2 from = ground(before), to = ground(bodies_[index].pose.position);
    for (std::size_t k = 0; k < armed_.size(); ++k) {
        const Tripwire wire = armed_[k];
        const auto knows = [&](const std::vector<Tripwire>& wires) { return std::ranges::find(wires, wire) != wires.end(); };
        if (!are_crossing(from, to, ground(wire.from), ground(wire.to)) || knows(minds_[index].knowledge.tripwires) || knows(plans_[index].wires)) continue;
        constexpr float tied_m = 0.3f;  // на такой высоте привязана
        const Vec2 tied = ground(wire.from);
        const Vec3 grenade{tied.x, tied.y, parts_.terrain->height_at(tied) + tied_m};
        launches.push_back({std::nullopt, charge_, grenade, grenade - Vec3{0.0f, 0.0f, tied_m}});
        events_.push_back({bodies_[index].id, WireTripped{bodies_[index].id, wire}});
        events_.push_back({std::nullopt, Sound{SoundKind::Incoming, grenade, settings_.fuse_pop_audible_m}});  // хлопнул запал: сейчас рванёт
        armed_.erase(armed_.begin() + static_cast<std::ptrdiff_t>(k));
        --k;
    }
}

void Battle::record() {
    parts_.journal->record({clock_, bodies_, minds_, projectiles_.flying, events_, decisions_});
}

std::uint64_t Battle::digest() const {
    Digest d;
    d.all(clock_.tick, bodies_, minds_, projectiles_, events_, decisions_);
    for (const Schedule& s : schedules_) d.all(s.next_think, s.under_fire_until, s.ended_at, s.shot_at);
    for (const BlockedShots& b : blocked_shots_) d.all(b.from, b.targets);
    for (const CoverMemory& m : cover_memory_) {
        d.all(m.from, m.searched_at, m.urgent_since, m.under_fire);
        for (const CoverSpot& spot : m.spots) {
            d.all(spot.position, spot.stance, spot.gives, spot.path_length_m, spot.is_current, spot.can_return_fire, spot.saves_from);
        }
        for (const Threat& threat : m.threats) d.all(threat.type, threat.direction, threat.direction_error_rad);
    }
    // Пока все в отделении молчат, бой тот же, что без отделений.
    for (std::size_t i = 0; i < heard_.size(); ++i) {
        if (heard_[i]) d.all(i, heard_[i]->order, heard_[i]->due);
    }
    d.all(standing_, asked_);
    for (std::size_t i = 0; i < plans_.size(); ++i) {
        if (!plans_[i].told.empty() || plans_[i].spoken.rounds_at_first) d.all(i, plans_[i]);
    }
    return d.value();
}

}  // namespace callsign
