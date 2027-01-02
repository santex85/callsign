#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <stdexcept>
#include <type_traits>
#include <utility>

#include "callsign/viewer/viewer.hpp"
#include "film_part.hpp"
#include "numbers.hpp"

namespace callsign::viewer {
namespace {

std::int64_t number(WeaponId id) { return id == WeaponId{} ? -1 : std::int64_t{id.value}; }

bool same(const Vec3& a, const Vec3& b) { return a == b; }

bool same(const Order& a, const Order& b) { return a.kind == b.kind && a.place == b.place && a.risk == b.risk && a.watch == b.watch; }

bool same(const Activity& a, const Activity& b) {
    return a.action.kind == b.action.kind && same(a.action.target, b.action.target) && a.action.stance == b.action.stance &&
           a.action.target_stance == b.action.target_stance &&
           a.phase == b.phase && a.route == b.route;
}

bool same(const std::vector<Wound>& a, const std::vector<Wound>& b) {
    return std::equal(a.begin(), a.end(), b.begin(), b.end(), [](const Wound& x, const Wound& y) {
        return x.region == y.region && percent(x.severity) == percent(y.severity) && percent(x.bleeding) == percent(y.bleeding);
    });
}

// Кто, чья сторона, x, y, ошибка места, уверенность, когда замечен, состояние, поза. -1: боец не понял.
std::vector<std::int64_t> numbers(const Contact& c) {
    return {c.subject ? std::int64_t{c.subject->value} : -1,
            c.side ? static_cast<int>(*c.side) : -1,
            centimeters(c.last_position.x),
            centimeters(c.last_position.y),
            centimeters(c.position_error_m),
            percent(c.confidence),
            c.last_noticed,
            c.condition ? static_cast<int>(*c.condition) : -1,
            c.stance ? static_cast<int>(*c.stance) : -1};
}

// Вид, направление, ошибка направления, уверенность, опасность, время в десятых, можно ли ответить,
// что спасает (по биту на Protection), x и y источника.
std::vector<std::int64_t> numbers(const Threat& t) {
    std::int64_t saved_by = 0;
    for (const Protection p : t.saved_by) saved_by |= std::int64_t{1} << static_cast<int>(p);
    return {t.type == ThreatTypeId{} ? -1 : std::int64_t{t.type.value},
            degrees(std::atan2(t.direction.y, t.direction.x)),
            degrees(t.direction_error_rad),
            percent(t.confidence),
            percent(t.danger),
            t.time_to_react_s ? rounded(*t.time_to_react_s, 10.0) : missing,
            static_cast<int>(t.can_respond),
            saved_by,
            t.source ? centimeters(t.source->x) : missing,
            t.source ? centimeters(t.source->y) : missing};
}

}  // namespace

class Collector {
public:
    explicit Collector(Film& film) : film_(film) {
        const std::size_t count = film_.setup.fighters.size();
        film_.fighters.resize(count);
        voices_.resize(count);
        heard_.resize(count);
        asked_.resize(count);
    }

    // Кадр из записи или прямо из цикла боя.
    template <class AnyFrame>
    void add(const AnyFrame& frame) {
        const Tick tick = frame.clock.tick;
        std::vector<bool> decided(frame.bodies.size(), false);
        for (const DecisionRecord& record : frame.decisions) {
            decided.at(record.fighter.value) = true;
            Choice choice{tick, option(record.decision), {}};
            for (const RejectedOption& other : record.decision.rejected) {
                choice.rejected.push_back({false, other.action, other.score, text(other.reason.text), other.reason.arguments});
            }
            FighterFilm& fighter = film_.fighters.at(record.fighter.value);
            fighter.choices.push_back(std::move(choice));
            fighter.refused.put({tick, refused(record.decision, frame.minds[record.fighter.value].order.kind)});
        }
        for (std::size_t i = 0; i < frame.bodies.size(); ++i) {
            if (heard_[i] && same(heard_[i]->order, frame.minds[i].order)) {
                voices_[i] = heard_[i]->voice;
                if (voices_[i].reason == OrderReason::Player) asked_[i].word = Word::Taken;
                heard_[i].reset();
            }
            add_fighter(film_.fighters.at(i), frame.bodies[i], frame.minds[i], voices_[i], tick, decided[i] || tick % known_every == 0);
        }
        for (const Event& event : frame.events) add_event(event, frame, tick);
        for (std::size_t i = 0; i < asked_.size(); ++i) {
            const PlayerAsked& ask = asked_[i].ask;
            film_.fighters[i].asked.put({tick, static_cast<int>(ask.kind), centimeters(ask.place.x), centimeters(ask.place.y), static_cast<int>(ask.risk), static_cast<int>(asked_[i].word)});
        }
        for (const Projectile& p : frame.projectiles) {
            // Родившийся на этом шаге мог лететь меньше целого шага.
            const float flown_s = std::min(p.age_s, frame.clock.dt());
            film_.flights.push_back({tick, number(p.weapon), p.position - p.velocity * flown_s, p.position});
        }
    }

private:
    static constexpr Tick known_every = 5;

    // Кто отдал бойцу последний услышанный приказ и почему.
    struct Voice {
        std::int64_t from = -1;
        OrderReason reason = OrderReason::None;
        Why why = {};
    };
    // Приказ услышан, но боец за него ещё не взялся.
    struct Heard {
        Order order;
        Voice voice;
    };
    struct Asked {
        PlayerAsked ask;
        Word word = Word::NotSaid;
    };

    std::size_t text(const std::string& line) {
        const auto [found, added] = numbers_.try_emplace(line, film_.texts.size());
        if (added) film_.texts.push_back(line);
        return found->second;
    }
    // Каким делом исполняют такой приказ: прикрывают, помогают раненому или просто идут к месту.
    static Job job_of(OrderKind order) { return order == OrderKind::Cover ? Job::Suppress : order == OrderKind::Rescue ? Job::Aid : Job::Obey; }

    static constexpr std::int64_t no_thought = -1, obeying = -2;
    std::int64_t refused(const Decision& d, OrderKind order) {
        // Видит врага и стреляет по нему: тоже прикрывает.
        if (d.action.job == job_of(order) || (order == OrderKind::Cover && d.action.job == Job::Fight)) return obeying;
        const auto found = std::ranges::find(d.rejected, job_of(order), [](const RejectedOption& o) { return o.action.job; });
        return found == d.rejected.end() ? no_thought : static_cast<std::int64_t>(text(found->reason.text));
    }

    Option option(const Decision& d) { return {d.keep_current, d.action, d.score, text(d.reason.text), d.reason.arguments}; }

    static void add_fighter(FighterFilm& film, const Body& body, const Mind& mind, const Voice& voice, Tick tick, bool take_known) {
        const Pose& pose = body.pose;
        film.body.put({tick, centimeters(pose.position.x), centimeters(pose.position.y), centimeters(pose.position.z),
                       degrees(pose.facing_rad), static_cast<int>(pose.stance), pose.exposed, static_cast<int>(body.condition)});
        const Loadout& kit = body.loadout;
        film.ammo.put({tick, kit.rounds_loaded, kit.rounds_spare, kit.grenades, kit.bandages});
        const FighterState& s = mind.state;
        std::array<std::int64_t, static_cast<std::size_t>(MomentKind::Voice) + 1> lived{}, past{};  // сила каждого пережитого в этом бою и след прошлых, по порядку MomentKind
        for (const Influence& influence : s.influences) lived[static_cast<std::size_t>(influence.kind)] = percent(influence.strength), past[static_cast<std::size_t>(influence.kind)] = percent(influence.lasting);
        film.state.put({tick, percent(s.suppression), percent(s.fear), static_cast<int>(s.fear_stage), percent(s.fatigue),
                        percent(s.stress), percent(s.blood_loss), percent(s.trust_in_commander), percent(s.experience),
                        rounded(s.hours_awake, 10.0)});
        film.lived.put({tick, lived[0], lived[1], lived[2], lived[3], lived[4], lived[5], lived[6], lived[7],
                        past[0], past[1], past[2], past[3], past[4], past[5], past[6], past[7]});
        film.why.put({tick, static_cast<int>(voice.why.motive), static_cast<int>(voice.why.lived)});
        const Order& order = mind.order;
        film.order.put({tick, static_cast<int>(order.kind), centimeters(order.place.x), centimeters(order.place.y),
                        centimeters(order.radius_m), static_cast<int>(order.risk), voice.from, static_cast<int>(voice.reason)});
        if (film.wounds.empty() ? !s.wounds.empty() : !same(film.wounds.back().wounds, s.wounds)) {
            film.wounds.push_back({tick, s.wounds});
        }
        Activity now{tick, mind.activity.action, mind.activity.phase, mind.activity.route};
        if (film.activity.empty() || !same(film.activity.back(), now)) film.activity.push_back(std::move(now));
        if (!take_known) return;
        Known known{tick, {}, {}};
        for (const Contact& c : mind.knowledge.contacts) known.contacts.push_back(numbers(c));
        for (const Threat& t : mind.knowledge.threats) known.threats.push_back(numbers(t));
        const Known nothing;
        const Known& last = film.known.empty() ? nothing : film.known.back();
        if (known.contacts != last.contacts || known.threats != last.threats) film.known.push_back(std::move(known));
    }

    template <class AnyFrame>
    void add_event(const Event& event, const AnyFrame& frame, Tick tick) {
        Mark mark;
        mark.tick = tick;
        mark.cause = event.cause;
        mark.target = event_target(event.body);
        if (mark.target) mark.place = frame.bodies[mark.target->value].pose.position;
        std::visit([&](const auto& body) {
            using T = std::decay_t<decltype(body)>;
            if constexpr (std::is_same_v<T, ShotFired>) {
                mark.kind = Happening::Shot;
                mark.item = number(body.weapon);
                mark.place = body.muzzle;
            } else if constexpr (std::is_same_v<T, NearMiss>) {
                mark.kind = Happening::NearMiss;
                mark.item = number(body.weapon);
                mark.place = body.closest_point;
            } else if constexpr (std::is_same_v<T, Hit>) {
                mark.kind = Happening::Hit;
                mark.item = number(body.weapon);
                mark.detail = static_cast<int>(body.wound.region);
            } else if constexpr (std::is_same_v<T, Explosion>) {
                mark.kind = Happening::Explosion;
                mark.item = number(body.weapon);
                mark.place = body.position;
            } else if constexpr (std::is_same_v<T, SelfAid>) {
                mark.kind = Happening::SelfAid;
            } else if constexpr (std::is_same_v<T, FlareLit>) {
                mark.kind = Happening::Flare;
                mark.item = body.type.value;
                mark.place = body.position;
                mark.detail = rounded(static_cast<float>(film_.catalog.flares.at(body.type.value).numbers.at("burn_time_s").value),
                                      film_.ticks_per_second);
            } else if constexpr (std::is_same_v<T, OrderGiven>) {
                // Приказ доходит на следующем шаге, по тому же правилу, что в Battle::hear_order.
                const Body& target = frame.bodies[body.target.value];
                const bool active = target.condition == Condition::Active;
                const bool hears = active && length(target.pose.position - body.from) <= body.audible_radius_m;
                Word& word = asked_[body.target.value].word;
                // Командир повторяет приказ. Кто за него уже взялся, тот взялся.
                if (body.reason == OrderReason::Player && word != Word::Taken) word = hears ? Word::Heard : active ? Word::TooFar : Word::Out;
                if (hears) {
                    heard_[body.target.value] = {body.order, {event.cause ? std::int64_t{event.cause->value} : -1, body.reason, body.why}};
                    return;
                }
                mark.kind = Happening::Unheard;
                mark.item = static_cast<int>(body.order.kind);
                mark.detail = active ? 0 : 1;
            } else if constexpr (std::is_same_v<T, ReportGiven>) {
                mark.kind = Happening::Voice;
                mark.place = body.from;
            } else if constexpr (std::is_same_v<T, WireTripped>) {
                return;  // взрыв придёт отдельным событием
            } else if constexpr (std::is_same_v<T, PlayerAsked>) {
                asked_[body.target.value] = {body, Word::NotSaid};
                return;
            } else if constexpr (std::is_same_v<T, LivedThrough>) {
                return;  // видно в состоянии бойца
            } else {
                static_assert(std::is_same_v<T, Sound>, "новое событие: решить, как его показать");
                mark.place = body.origin;
                switch (body.kind) {
                    case SoundKind::Incoming: mark.kind = Happening::Incoming; break;
                    case SoundKind::Voice: mark.kind = Happening::Voice; break;
                    case SoundKind::Reload: mark.kind = Happening::Reload; break;
                    // Выстрел, взрыв и пролёт уже есть отдельными событиями, а шагов слишком много.
                    case SoundKind::Shot:
                    case SoundKind::BulletCrack:
                    case SoundKind::Explosion:
                    case SoundKind::Footsteps: return;
                }
            }
            film_.marks.push_back(mark);
        }, event.body);
    }

    Film& film_;
    std::vector<Voice> voices_;
    std::vector<std::optional<Heard>> heard_;
    std::vector<Asked> asked_;
    std::map<std::string, std::size_t> numbers_;
};

void Track::put(Row row) {
    if (!rows.empty() && std::equal(row.begin() + 1, row.end(), rows.back().begin() + 1, rows.back().end())) return;
    rows.push_back(std::move(row));
}

Film collect_film(BattleRecord& record, std::string note, std::string file) {
    Film film;
    film.note = std::move(note);
    film.file = std::move(file);
    film.state = record.state();
    film.setup = record.setup();
    film.catalog = record.catalog();
    Collector collector(film);
    std::size_t done = 0;
    for (; done < record.frame_count(); ++done) {
        RecordedFrame frame;
        try {
            frame = record.read(done);
        } catch (const std::runtime_error&) {
            film.state = RecordState::Damaged;  // шаг испорчен внутри, дальше читать нельзя
            break;
        }
        film.ticks_per_second = frame.clock.ticks_per_second;
        film.last_tick = frame.clock.tick;
        collector.add(frame);
    }
    if (done == 0) throw std::runtime_error("в записи нет ни одного целого шага, показывать нечего");
    return film;
}

LiveFilm::LiveFilm(const BattleSetup& setup, const Catalog& catalog, std::string title) {
    film_.setup = setup;
    film_.catalog = catalog;
    film_.title = std::move(title);
    collector_ = std::make_unique<Collector>(film_);
}
LiveFilm::~LiveFilm() = default;

void LiveFilm::add(const Frame& frame) {
    film_.ticks_per_second = frame.clock.ticks_per_second;
    film_.last_tick = frame.clock.tick;
    collector_->add(frame);
}

void LiveFilm::write_page(const std::string& live, std::ostream& out) {
    forget_sent();
    film_.first_tick = film_.last_tick;
    film_.live = live;
    viewer::write_page(film_, out);
    texts_sent_ = film_.texts.size();
}

void LiveFilm::write_part(bool over, const StepTimes& times, std::ostream& out) {
    write_film_part(film_, film_.first_tick, texts_sent_, over, times, out);
    forget_sent();
    film_.first_tick = film_.last_tick;
    texts_sent_ = film_.texts.size();
}

void LiveFilm::forget_sent() {
    const auto keep_last = [](auto& list) {
        if (list.size() > 1) list.erase(list.begin(), list.end() - 1);
    };
    for (FighterFilm& f : film_.fighters) {
        for (Track* track : {&f.body, &f.ammo, &f.state, &f.order, &f.lived, &f.why, &f.asked, &f.refused}) keep_last(track->rows);
        keep_last(f.wounds);
        keep_last(f.activity);
        keep_last(f.known);
        keep_last(f.choices);
    }
    film_.marks.clear();
    film_.flights.clear();
}

}  // namespace callsign::viewer
