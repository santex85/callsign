#include "callsign/knowledge/knowledge.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <optional>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

#include "callsign/contracts/formulas.hpp"

namespace callsign {
namespace {

// Признаки опасности. Имя признака это конец имени числа в threats.toml: danger_shot, half_shot_m.
enum Cue : std::size_t { Person, Shot, Bullet, Crack, Incoming, Blast, Fragment, Flash, cue_count };
constexpr std::array<const char*, cue_count> cue_names{"person", "shot", "bullet", "crack", "incoming", "explosion", "fragment", "flare"};

// Строка каталога угроз, о которой боец умеет судить.
struct Kind {
    ThreatTypeId type;
    std::vector<Protection> saved_by;
    CanRespond can_respond = CanRespond::No;
    std::optional<float> warning_s;
    float fade_s = 0.0f;
    std::array<std::optional<float>, cue_count> danger;
    std::array<std::optional<float>, cue_count> half_m;

    bool from_person() const { return danger[Person].has_value(); }

    // На расстоянии half_m опасность вдвое меньше, чем вплотную.
    float danger_at(Cue cue, std::optional<float> distance) const {
        const float worst = *danger[cue];
        if (!distance || !half_m[cue]) return worst;
        const float share = *distance / *half_m[cue];
        return worst / (1.0f + share * share);
    }
};

struct Numbers {
    float half_confidence_s, forget_below, gone_confidence, review_s, spread_mps, spread_max_m, spread_observation_factor;
    float match_sigma, heard_range_error, wire_error_m, turn, flare_error, same_direction, same_danger;
    float sure_seen, sure_flash, sure_heard, sure_felt, sure_told;
    float unknown_share, nerves_factor, sharp_rise, warning_experience, close_m, newcomer_share, familiar_radius_m, lost_m;
    std::size_t enemies, friends, threats;

    explicit Numbers(const ParameterTable& table) {
        const auto get = [&](const char* name) { return static_cast<float>(table.at(name).value); };
        half_confidence_s = get("half_confidence_s");
        forget_below = get("forget_below");
        gone_confidence = get("gone_confidence");
        review_s = get("review_s");
        spread_mps = get("spread_mps");
        spread_max_m = get("spread_max_m");
        spread_observation_factor = get("spread_observation_factor");
        match_sigma = get("match_sigma");
        heard_range_error = get("heard_range_error");
        wire_error_m = get("wire_error_m");
        turn = get("direction_spread_deg_s") * pi / 180.0f;
        flare_error = get("flare_error_deg") * pi / 180.0f;
        same_direction = get("same_direction_deg") * pi / 180.0f;
        same_danger = get("same_danger");
        sure_seen = get("sure_seen");
        sure_flash = get("sure_flash");
        sure_heard = get("sure_heard");
        sure_felt = get("sure_felt");
        sure_told = get("sure_told");
        unknown_share = get("unknown_share");
        nerves_factor = get("nerves_factor");
        sharp_rise = get("sharp_rise");
        warning_experience = get("warning_experience");
        close_m = get("close_m");
        newcomer_share = get("newcomer_share");
        familiar_radius_m = get("familiar_radius_m");
        lost_m = get("lost_m");
        const auto count = [&](const char* name) { return static_cast<std::size_t>(std::max(get(name), 0.0f)); };
        enemies = count("remembered_enemies");
        friends = count("remembered_friends");
        threats = count("remembered_threats");
        if (!(half_confidence_s > 0.0f && review_s > 0.0f && forget_below > 0.0f && match_sigma > 0.0f && flare_error > 0.0f &&
              spread_observation_factor > 0.0f && nerves_factor > 0.0f && close_m > 0.0f && familiar_radius_m > 0.0f &&
              sharp_rise > 0.0f)) {
            throw std::invalid_argument("недопустимое число памяти");
        }
        if (!(spread_mps >= 0.0f && turn >= 0.0f && heard_range_error >= 0.0f)) throw std::invalid_argument("ошибка не может убывать сама");
    }
};

// Человек в памяти, пока идёт обновление.
struct Remembered {
    Contact contact;
    std::vector<float> danger;  // по одному на каждую угрозу от человека
    std::vector<const Threat*> before;  // какой она была на прошлом шаге, если была
    bool is_new = false;
    bool noticed = false;  // на этом шаге о нём что-то узнали
    bool fired = false;    // на этом шаге он, похоже, стрелял
};

// Угроза, за которой боец никого не помнит.
struct Loose {
    Threat threat;
    float before = 0.0f;
};

bool in_action(const Contact& contact) { return contact.condition.value_or(Condition::Active) == Condition::Active; }

Vec3 flat(Vec3 way) {
    const float size = std::hypot(way.x, way.y);
    return size > 0.01f ? Vec3{way.x / size, way.y / size, 0.0f} : way;
}

float angle_between(Vec3 a, Vec3 b) {
    const float size = length(a) * length(b);
    return size > 0.0f ? std::acos(std::clamp(dot(a, b) / size, -1.0f, 1.0f)) : 0.0f;
}

// Во сколько раз расхождение больше обычной ошибки двух мнений.
float misfit(float apart, float error_a, float error_b) { return apart / std::max(std::hypot(error_a, error_b), 0.001f); }

float weight(const Threat& threat) { return threat.danger * threat.confidence; }

class Memory final : public KnowledgePart {
public:
    Memory(const Catalog& catalog, const ParameterTable& numbers) : n_(numbers) {
        for (const WeaponType& weapon : catalog.weapons) weapons_.push_back(weapon.kind);
        for (std::size_t i = 0; i < catalog.threats.size(); ++i) add_kind(static_cast<std::uint32_t>(i), catalog.threats[i]);
    }

    KnowledgeResult update(const KnowledgeInput& in) const override {
        if (!in.side) throw std::invalid_argument("память не знает, за кого боец: KnowledgeInput::side пусто");
        return Update(*this, in).run();
    }

private:
    void add_kind(std::uint32_t id, const ThreatType& type) {
        Kind kind{{id}, type.saved_by, type.can_respond, {}, 0.0f, {}, {}};
        bool known = false;
        for (const auto& [name, number] : type.numbers.all()) {
            if (name.rfind("danger_", 0) != 0) continue;
            const auto cue = std::find(cue_names.begin(), cue_names.end(), name.substr(7));
            if (cue == cue_names.end()) throw std::invalid_argument("угроза «" + type.name + "»: нет такого признака, " + name);
            const auto index = static_cast<std::size_t>(cue - cue_names.begin());
            kind.danger[index] = static_cast<float>(number.value);
            const std::string half = "half_" + std::string(*cue) + "_m";
            if (type.numbers.contains(half)) kind.half_m[index] = static_cast<float>(type.numbers.at(half).value);
            if (!(number.value >= 0.0 && number.value <= 1.0) || (kind.half_m[index] && !(*kind.half_m[index] > 0.0f))) {
                throw std::invalid_argument("угроза «" + type.name + "»: недопустимое число, " + name);
            }
            known = true;
        }
        if (!known) return;  // признаков ещё нет, заметить такую угрозу боец не может
        kind.fade_s = static_cast<float>(type.numbers.at("fade_s").value);
        if (!(kind.fade_s > 0.0f)) throw std::invalid_argument("угроза «" + type.name + "»: fade_s должно быть больше нуля");
        if (type.numbers.contains("warning_time_s")) kind.warning_s = static_cast<float>(type.numbers.at("warning_time_s").value);
        if (kind.from_person()) persons_.push_back(kinds_.size());
        kinds_.push_back(std::move(kind));
    }

    const Kind* kind_of(ThreatTypeId type) const {
        const auto found = std::find_if(kinds_.begin(), kinds_.end(), [&](const Kind& kind) { return kind.type == type; });
        return found == kinds_.end() ? nullptr : &*found;
    }

    // Одно обновление памяти одного бойца. Живёт только внутри вызова.
    class Update {
    public:
        Update(const Memory& memory, const KnowledgeInput& in)
            : m_(memory), n_(memory.n_), in_(in), here_(in.self.position),
              period_(std::max<Tick>(1, std::lround(n_.review_s * static_cast<float>(in.clock.ticks_per_second)))) {}

        KnowledgeResult run() {
            recall();
            grow_old();
            // Сначала увиденное: тогда звук и пулю есть кому приписать.
            for (const Percept& percept : in_.percepts) {
                if (const auto* seen = std::get_if<SeenFighter>(&percept)) see(*seen);
            }
            for (const Percept& percept : in_.percepts) {
                if (const auto* sound = std::get_if<HeardSound>(&percept)) hear(*sound);
            }
            for (const Percept& percept : in_.percepts) {
                if (const auto* felt = std::get_if<FeltDanger>(&percept)) feel(*felt);
                if (const auto* flare = std::get_if<SeenFlare>(&percept)) notice(Flash, flare->direction, n_.flare_error, std::nullopt, n_.sure_seen);
                if (const auto* empty = std::get_if<LookedEmpty>(&percept)) doubt(*empty);
                if (const auto* report = std::get_if<HeardReport>(&percept)) listen(*report);
                if (const auto* found = std::get_if<FoundWire>(&percept)) remember(found->wire);
            }
            forget();
            explain();
            return finish();
        }

    private:
        // --- Что помнил на прошлом шаге ---

        void recall() {
            const Knowledge& previous = in_.previous;
            std::vector<bool> taken(previous.threats.size(), false);
            people_.reserve(previous.contacts.size() + in_.percepts.size());
            for (const Contact& contact : previous.contacts) {
                Remembered& person = people_.emplace_back(blank(contact));
                for (std::size_t i = 0; i < previous.threats.size(); ++i) {
                    const Threat& threat = previous.threats[i];
                    if (taken[i] || threat.source != contact.last_position) continue;
                    for (std::size_t k = 0; k < m_.persons_.size(); ++k) {
                        if (m_.kinds_[m_.persons_[k]].type != threat.type) continue;
                        person.danger[k] = threat.danger;
                        person.before[k] = &threat;
                        taken[i] = true;
                    }
                }
            }
            for (std::size_t i = 0; i < previous.threats.size(); ++i) {
                if (!taken[i]) loose_.push_back({previous.threats[i], weight(previous.threats[i])});
            }
        }

        Remembered blank(const Contact& contact) const {
            return {contact, std::vector<float>(m_.persons_.size(), 0.0f), std::vector<const Threat*>(m_.persons_.size(), nullptr)};
        }

        // --- Время идёт ---

        bool review_time() const { return in_.clock.tick % period_ == 0; }
        float period_s() const { return static_cast<float>(period_) * in_.clock.dt(); }
        float fading(const Kind& kind) const { return std::pow(0.5f, period_s() / kind.fade_s); }

        void grow_old() {
            const float spread = n_.spread_mps * std::pow(n_.spread_observation_factor, 1.0f - 2.0f * in_.character.observation) * period_s();
            for (Remembered& person : people_) {
                Contact& contact = person.contact;
                const Tick age = in_.clock.tick - contact.last_noticed;
                if (age <= 0 || age % period_ != 0) continue;
                // Сразу забывается быстро, потом всё медленнее: половина через half_confidence_s, четверть через три таких срока.
                // Спад зависит только от самой уверенности, поэтому после звука всё идёт так же, как после взгляда.
                contact.confidence /= 1.0f + contact.confidence * period_s() / n_.half_confidence_s;
                // Он мог уйти. Упавший никуда не уйдёт.
                if (in_action(contact)) contact.position_error_m = std::max(contact.position_error_m, std::min(contact.position_error_m + spread, n_.spread_max_m));
            }
            for (Loose& loose : loose_) {
                Threat& threat = loose.threat;
                if (threat.time_to_react_s) {
                    *threat.time_to_react_s -= in_.clock.dt();
                    if (*threat.time_to_react_s <= 0.0f) threat.time_to_react_s.reset();
                }
                if (!review_time()) continue;
                const Kind* kind = m_.kind_of(threat.type);
                if (kind) threat.confidence *= fading(*kind);
                threat.direction_error_rad = std::min(threat.direction_error_rad + n_.turn * period_s(), pi);
            }
        }

        // --- Ощущения ---

        static constexpr std::size_t nobody = static_cast<std::size_t>(-1);

        // Кто из тех, о ком он помнит, лучше всего подходит. fit возвращает расхождение или nullopt.
        template <class Fit>
        std::size_t best(Fit fit, bool only_noticed = false) const {
            std::size_t found = nobody;
            float smallest = n_.match_sigma;
            for (std::size_t i = 0; i < people_.size(); ++i) {
                if (only_noticed && !people_[i].noticed) continue;
                std::optional<float> value;
                if constexpr (std::is_invocable_v<Fit, const Contact&>) value = fit(people_[i].contact);
                else value = fit(people_[i].contact, people_[i]);
                if (value && (*value < smallest || (found == nobody && *value <= smallest))) {
                    smallest = *value;
                    found = i;
                }
            }
            return found;
        }

        static float place_misfit(const Contact& contact, Vec3 place, float error) {
            return misfit(length(contact.last_position - place), contact.position_error_m, error);
        }

        std::size_t anyone_at(Vec3 place, float error) const {
            return best([&](const Contact& c) -> std::optional<float> {
                if (!in_action(c)) return std::nullopt;
                return place_misfit(c, place, error);
            });
        }

        // То же среди тех, кого он только слышал.
        std::size_t unnamed_at(Vec3 place, float error) const {
            return best([&](const Contact& c) -> std::optional<float> {
                if (c.subject || !in_action(c)) return std::nullopt;
                return place_misfit(c, place, error);
            });
        }

        Remembered& meet(Contact contact) {
            people_.push_back(blank(contact));
            people_.back().is_new = true;
            return people_.back();
        }

        // Того, кого боец знает в лицо, звук делает вероятнее, но не увиденным: last_noticed остаётся прежним.
        void notice_again(Remembered& person, float sure, bool seen) const {
            person.noticed = true;
            person.contact.confidence = std::max(person.contact.confidence, sure);
            person.contact.gone_since.reset();
            person.contact.there = 1.0f;
            if (seen || !person.contact.subject) person.contact.last_noticed = in_.clock.tick;
        }

        void see(const SeenFighter& seen) {
            // Не разобрал, свой или чужой: тогда и знакомого боец узнаёт только по месту.
            const bool clear = seen.side.has_value();
            const float sure = seen.firing && !clear ? n_.sure_flash : n_.sure_seen;
            const std::optional<FighterId> subject = seen.subject;
            std::size_t who = nobody;
            for (std::size_t i = 0; subject && i < people_.size(); ++i) {
                if (people_[i].contact.subject == subject) who = i;
            }
            const bool stranger = who != nobody && !clear && place_misfit(people_[who].contact, seen.position, seen.position_error_m) > n_.match_sigma;
            if (!subject) {
                who = anyone_at(seen.position, seen.position_error_m);
            } else if (who != nobody && !stranger) {
                // Нашёлся тот, кого потерял. Кого слышал на этом месте, это, видимо, он и был.
                if (in_.clock.tick - people_[who].contact.last_noticed > period_) {
                    const std::size_t heard = unnamed_at(seen.position, seen.position_error_m);
                    if (heard != nobody) {
                        for (std::size_t k = 0; k < m_.persons_.size(); ++k) people_[who].danger[k] = std::max(people_[who].danger[k], people_[heard].danger[k]);
                        std::optional<Tick>& fired = people_[who].contact.fired_at_me;
                        fired = std::max(fired, people_[heard].contact.fired_at_me);  // пусто меньше любого шага
                        people_.erase(people_.begin() + static_cast<std::ptrdiff_t>(heard));
                        if (heard < who) --who;
                    }
                }
            } else {
                who = unnamed_at(seen.position, seen.position_error_m);
            }

            const bool fresh = who == nobody;
            Remembered& person = fresh ? meet({0, std::nullopt, std::nullopt, seen.position, seen.position_error_m, sure, in_.clock.tick, std::nullopt}) : people_[who];
            Contact& contact = person.contact;
            if (subject && !stranger) contact.subject = subject;
            if (clear) contact.side = seen.side;
            // Человека видит на месте. Вспышка уточняет место, только если прежнее было хуже.
            if (clear || !seen.firing || seen.position_error_m < contact.position_error_m) {
                contact.last_position = seen.position;
                contact.position_error_m = seen.position_error_m;
            }
            if (seen.condition) {
                contact.condition = seen.condition;
                contact.still_since.reset();
            } else if (in_action(contact)) {  // залёг или ранен, не понял. Убитого убитым и помнит
                contact.condition.reset();
                if (!contact.still_since) contact.still_since = in_.clock.tick;
            }
            if (seen.stance) contact.stance = seen.stance;  // по вспышке позы не видно, тогда помнит прежнюю
            notice_again(person, sure, subject && !stranger);
            person.fired = person.fired || seen.firing;
            if (seen.firing) contact.shot_at = in_.clock.tick;
            if (seen.firing) alarm(person, Shot, length(contact.last_position - here_));
        }

        // Смотрит на место и никого не видит: чем дольше, тем меньше верит, что он там (правило Байеса).
        // Что человек где-то рядом, это не отменяет: пропал из виду, а не исчез.
        void doubt(const LookedEmpty& empty) {
            for (Remembered& person : people_) {
                if (person.contact.id != empty.contact || person.noticed || person.is_new) continue;
                float& there = person.contact.there;
                there = there * (1.0f - empty.missed) / (1.0f - there * person.contact.confidence * empty.missed);
                if (there <= n_.gone_confidence) person.contact.gone_since = in_.clock.tick;
            }
        }

        void hear(const HeardSound& sound) {
            switch (sound.kind) {
                case SoundKind::BulletCrack: return notice(Crack, flat(sound.direction), sound.direction_error_rad, sound.distance_m, n_.sure_heard);
                case SoundKind::Incoming:
                    incoming_ = true;
                    return notice(Incoming, sound.direction, sound.direction_error_rad, sound.distance_m, n_.sure_heard);
                case SoundKind::Explosion:
                    if (sound.distance_m) check_wires(sound);
                    return notice(Blast, sound.direction, sound.direction_error_rad, sound.distance_m, n_.sure_heard);
                case SoundKind::Shot:
                case SoundKind::Footsteps:
                case SoundKind::Reload:
                case SoundKind::Voice: break;
            }
            if (!sound.distance_m) {
                // Выстрел неизвестно где: остаётся только направление.
                if (sound.kind == SoundKind::Shot) notice(Shot, flat(sound.direction), sound.direction_error_rad, std::nullopt, n_.sure_heard);
                return;
            }
            // Высоту по звуку не понять, поэтому место на своём уровне.
            const Vec3 place = here_ + flat(sound.direction) * *sound.distance_m;
            const float error = *sound.distance_m * std::hypot(sound.direction_error_rad, n_.heard_range_error);
            // Ошибку слуха берём от ближнего из двух: выстрел издалека не спутать с выстрелом товарища под боком.
            // Звук оттуда, где свой: это он. Иначе враг, которого боец давно потерял, «отзывался» бы шагами соседа.
            const auto heard = [&](bool own) { return best([&](const Contact& c) -> std::optional<float> {
                if (!in_action(c) || (own && c.side != in_.side)) return std::nullopt;
                // Знакомого, которого давно потерял, по шагам не узнать: это может быть кто угодно. Стреляет там, где он был, скорее всего он.
                if (!own && sound.kind != SoundKind::Shot && c.subject && c.position_error_m > std::max(error, n_.lost_m)) return std::nullopt;
                const float nearer = std::min(length(c.last_position - here_) / *sound.distance_m, 1.0f);
                return place_misfit(c, place, error * nearer);
            }); };
            const std::size_t own = heard(true), who = own != nobody ? own : heard(false);
            Remembered& person = who == nobody ? meet({0, std::nullopt, std::nullopt, place, error, n_.sure_heard, in_.clock.tick, std::nullopt}) : people_[who];
            Contact& contact = person.contact;
            if (error < contact.position_error_m) {
                contact.last_position = place;
                contact.position_error_m = error;
            }
            if (sound.kind != SoundKind::Voice) {
                contact.condition = Condition::Active;
                contact.still_since.reset();
            }
            notice_again(person, n_.sure_heard, false);
            person.fired = person.fired || sound.kind == SoundKind::Shot;
            if (sound.kind == SoundKind::Shot) contact.shot_at = in_.clock.tick;
            if (sound.kind == SoundKind::Shot) alarm(person, Shot, length(contact.last_position - here_));
        }

        void feel(const FeltDanger& felt) {
            const bool fragment = felt.weapon.value < m_.weapons_.size() && m_.weapons_[felt.weapon.value] != WeaponKind::SmallArm;
            notice(fragment ? Fragment : Bullet, fragment ? felt.from_direction : flat(felt.from_direction), felt.direction_error_rad, felt.distance_m,
                   n_.sure_felt);
        }

        // --- Слова своих ---

        // Видит сам прямо сейчас: своим глазам верит больше, чем словам.
        bool in_sight(const Contact& c) const { return c.subject && in_.clock.tick - c.last_noticed <= period_; }

        void listen(const HeardReport& report) {
            const float sure = std::min(report.confidence, n_.sure_told);
            if (report.kind == ReportKind::Enemy || report.kind == ReportKind::Noise) told_enemy(report, sure);
            else if (report.kind == ReportKind::Wire) remember(report.wire.value());
            else if (report.kind == ReportKind::Fallen) told_fallen(report, sure);
            else told_about_self(report, sure);
        }

        // О ком речь. Имени врага не называют, поэтому только по месту: нынешнему или тому, что докладывали раньше.
        void told_enemy(const HeardReport& report, float sure) {
            const auto stranger_at = [&](Vec3 place, bool may_be_in_sight) {
                return best([&](const Contact& c) -> std::optional<float> {
                    if (c.side == in_.side || !in_action(c) || (!may_be_in_sight && in_sight(c))) return std::nullopt;
                    return place_misfit(c, place, report.place_error_m);
                });
            };
            std::size_t who = stranger_at(report.place, true);
            if (who == nobody && report.moved_from) who = stranger_at(*report.moved_from, false);
            // «Там кто-то есть»: чей, говорящий не знает.
            const std::optional<Side> enemy = report.kind == ReportKind::Noise ? std::nullopt : std::optional(other_side());
            Remembered& person = who == nobody ? meet({0, std::nullopt, enemy, report.place, report.place_error_m, sure, in_.clock.tick, std::nullopt}) : people_[who];
            if (enemy) person.contact.side = enemy, person.contact.told_at = in_.clock.tick;
            if (!in_sight(person.contact)) {
                person.contact.last_position = report.place;
                person.contact.position_error_m = report.place_error_m;
            }
            notice_again(person, sure, false);
        }

        // Говорящий жив и в сознании. Место его слышно только по голосу, точную память голос не заменит.
        void told_about_self(const HeardReport& report, float sure) {
            const float error = report.kind == ReportKind::InPlace ? report.place_error_m : std::hypot(report.place_error_m, length(report.place - here_) * n_.heard_range_error);
            const auto found = std::ranges::find_if(people_, [&](const Remembered& p) { return p.contact.subject == report.speaker; });
            Remembered& person = found != people_.end() ? *found : meet({0, report.speaker, in_.side, report.place, error, sure, in_.clock.tick, std::nullopt});
            Contact& contact = person.contact;
            contact.side = in_.side;
            contact.condition = Condition::Active;
            contact.still_since.reset();
            if (error < contact.position_error_m) {
                contact.last_position = report.place;
                contact.position_error_m = error;
            }
            if (report.kind == ReportKind::Wounded) contact.said_wounded = in_.clock.tick;
            if (report.kind == ReportKind::LowAmmo) contact.said_low_ammo = in_.clock.tick;
            notice_again(person, sure, false);
        }

        // Упавшего увидел другой. Кто и сам знает, что с ним, останется при своём.
        void told_fallen(const HeardReport& report, float sure) {
            if (!report.about) return;
            const auto found = std::ranges::find_if(people_, [&](const Remembered& p) { return p.contact.subject == report.about; });
            Remembered& person = found != people_.end() ? *found : meet({0, report.about, in_.side, report.place, report.place_error_m, sure, in_.clock.tick, std::nullopt});
            Contact& contact = person.contact;
            if (in_sight(contact) || (contact.condition && *contact.condition != Condition::Active)) return;
            contact.side = in_.side;
            contact.condition = Condition::Incapacitated;
            contact.last_position = report.place;
            contact.position_error_m = report.place_error_m;
            notice_again(person, sure, false);
        }

        // --- Растяжки ---

        Side other_side() const { return *in_.side == Side::Ours ? Side::Theirs : Side::Ours; }

        void remember(const Tripwire& wire) {
            if (std::ranges::find(wires_, wire) == wires_.end()) wires_.push_back(wire);
        }

        // Рвануло там, где стоят наши растяжки: там враг. Он успел уйти от проволоки, пока горел запал.
        void check_wires(const HeardSound& sound) {
            const Vec3 place = here_ + flat(sound.direction) * *sound.distance_m;
            const float error = *sound.distance_m * std::hypot(sound.direction_error_rad, n_.heard_range_error);
            const Tripwire* nearest = nullptr;
            float least = n_.match_sigma;
            for (const Tripwire& wire : wires_) {
                const float value = misfit(length(wire.from - place), error, n_.wire_error_m);
                if (wire.side == *in_.side && value <= least) least = value, nearest = &wire;
            }
            if (!nearest) return;
            const std::size_t who = anyone_at(nearest->from, n_.wire_error_m);
            if (who != nobody && people_[who].contact.side == in_.side) return;
            Remembered& person = who == nobody ? meet({0, std::nullopt, other_side(), nearest->from, n_.wire_error_m, n_.sure_heard, in_.clock.tick, std::nullopt}) : people_[who];
            person.contact.side = other_side();
            notice_again(person, n_.sure_heard, false);
        }

        void alarm(Remembered& person, Cue cue, std::optional<float> distance) const {
            for (std::size_t k = 0; k < m_.persons_.size(); ++k) {
                const Kind& kind = m_.kinds_[m_.persons_[k]];
                if (kind.danger[cue]) person.danger[k] = std::max(person.danger[k], kind.danger_at(cue, distance));
            }
        }

        // Признак, у которого есть только направление. Говорит обо всех угрозах, у которых он записан в данных.
        void notice(Cue cue, Vec3 direction, float error, std::optional<float> distance, float sure) {
            std::optional<std::size_t> shooter;  // ищем один раз и только если нужен
            for (const Kind& kind : m_.kinds_) {
                if (!kind.danger[cue]) continue;
                if (kind.from_person()) {
                    if (!shooter) shooter = culprit(direction, error);
                    if (*shooter != nobody) {
                        Remembered& person = people_[*shooter];
                        if (person.contact.side == in_.side) continue;  // это стрелял свой
                        const auto k = static_cast<std::size_t>(std::find_if(m_.persons_.begin(), m_.persons_.end(), [&](std::size_t i) { return &m_.kinds_[i] == &kind; }) - m_.persons_.begin());
                        person.danger[k] = std::max(person.danger[k], kind.danger_at(cue, distance));
                        if (cue == Bullet) person.contact.fired_at_me = in_.clock.tick;
                        notice_again(person, sure, false);
                        continue;
                    }
                }
                Threat threat;
                threat.type = kind.type;
                threat.direction = direction;
                threat.direction_error_rad = error;
                threat.confidence = sure;
                threat.danger = kind.danger_at(cue, distance);
                threat.saved_by = kind.saved_by;
                threat.can_respond = kind.can_respond;
                // Сколько осталось до взрыва, знает только тот, кто уже слышал подлёт.
                if (cue == Incoming && in_.state.experience >= n_.warning_experience) threat.time_to_react_s = kind.warning_s;
                // Щелчок одной пули слышен на соседних шагах с разных сторон, и чья она, по нему не понять. Поэтому он только
                // подтверждает стрелка, о котором боец уже думает, а нового не заводит.
                add(threat, cue != Crack || !kind.from_person());
            }
        }

        // На кого боец подумает, если опасность пришла с этой стороны. На своего, только если тот сейчас стрелял.
        std::size_t culprit(Vec3 direction, float error) const {
            return best([&](const Contact& c, const Remembered& person) -> std::optional<float> {
                if ((c.side == in_.side && !person.fired) || !in_action(c)) return std::nullopt;
                const Vec3 way = c.last_position - here_;
                return misfit(angle_between(flat(way), direction), std::atan2(c.position_error_m, length(way)), error);
            });
        }

        // Та же угроза с той же стороны это одна угроза.
        void add(const Threat& threat, bool may_be_new) {
            for (Loose& loose : loose_) {
                Threat& old = loose.threat;
                if (old.type != threat.type || misfit(angle_between(old.direction, threat.direction), old.direction_error_rad, threat.direction_error_rad) > n_.match_sigma) continue;
                if (threat.direction_error_rad < old.direction_error_rad) {
                    old.direction = threat.direction;
                    old.direction_error_rad = threat.direction_error_rad;
                    old.source = threat.source;
                }
                // Прежняя опасность со временем проходит. Вера в неё падает вдвое за fade_s, по ней и видно, сколько прошло.
                old.danger = std::max(threat.danger, old.danger * std::min(old.confidence / threat.confidence, 1.0f));
                old.confidence = std::max(old.confidence, threat.confidence);
                if (threat.time_to_react_s) old.time_to_react_s = std::min(old.time_to_react_s.value_or(*threat.time_to_react_s), *threat.time_to_react_s);
                return;
            }
            if (may_be_new) loose_.push_back({threat, 0.0f});
        }

        // --- Итог ---

        void forget() {
            std::erase_if(people_, [&](const Remembered& p) { return p.contact.confidence < n_.forget_below; });
            std::erase_if(loose_, [&](const Loose& l) { return l.threat.confidence < n_.forget_below; });
            // Всех не запомнить. Остаются ближние и те, в ком уверен.
            const auto value = [&](const Remembered& p) {
                return p.contact.confidence / (n_.close_m + length(p.contact.last_position - here_)) * (p.is_new ? n_.newcomer_share : 1.0f);
            };
            keep_best(people_, n_.enemies, [&](const Remembered& p) { return p.contact.side != in_.side; }, value);
            keep_best(people_, n_.friends, [&](const Remembered& p) { return p.contact.side == in_.side; }, value);
        }

        // Оставляет не больше limit лучших из подходящих. Порядок остальных не меняется.
        template <class Item, class Belongs, class Value>
        static void keep_best(std::vector<Item>& items, std::size_t limit, Belongs belongs, Value value) {
            std::vector<std::pair<float, std::size_t>> order;
            for (std::size_t i = 0; i < items.size(); ++i) {
                if (belongs(items[i])) order.push_back({-value(items[i]), i});
            }
            if (order.size() <= limit) return;
            std::sort(order.begin(), order.end());
            std::vector<bool> drop(items.size(), false);
            for (std::size_t i = limit; i < order.size(); ++i) drop[order[i].second] = true;
            std::size_t index = 0;
            std::erase_if(items, [&](const Item&) { return drop[index++]; });
        }

        // Стреляли неизвестно откуда, а теперь в той стороне кто-то заметен: видимо, это он.
        void explain() {
            std::erase_if(loose_, [&](const Loose& loose) {
                const Threat& threat = loose.threat;
                if (threat.source) return false;
                for (std::size_t k = 0; k < m_.persons_.size(); ++k) {
                    if (m_.kinds_[m_.persons_[k]].type != threat.type) continue;
                    const std::size_t who = best([&](const Contact& c) -> std::optional<float> {
                        if (c.side == in_.side || !in_action(c)) return std::nullopt;
                        const Vec3 way = c.last_position - here_;
                        return misfit(angle_between(flat(way), threat.direction), std::atan2(c.position_error_m, length(way)), threat.direction_error_rad);
                    }, true);
                    if (who == nobody) return false;
                    people_[who].danger[k] = std::max(people_[who].danger[k], threat.danger);
                    return true;
                }
                return false;
            });
        }

        Threat threat_from(const Remembered& person, std::size_t k) const {
            const Kind& kind = m_.kinds_[m_.persons_[k]];
            const Contact& contact = person.contact;
            const Vec3 way = contact.last_position - here_;
            const float distance = length(way);
            Threat threat;
            threat.type = kind.type;
            threat.direction = distance > 0.01f ? way * (1.0f / distance) : Vec3{std::cos(in_.self.facing_rad), std::sin(in_.self.facing_rad), 0.0f};
            threat.direction_error_rad = std::atan2(contact.position_error_m, distance);
            threat.source = contact.last_position;
            threat.confidence = contact.confidence;
            // Непонятно кто: опасен наполовину, а нервному чудится враг.
            const float share = contact.side ? 1.0f : std::min(n_.unknown_share * std::pow(n_.nerves_factor, 1.0f - 2.0f * in_.character.composure), 1.0f);
            const float calm = kind.danger_at(Person, distance) * share;
            // Стрелял недавно: опаснее обычного, потом это проходит.
            const float extra = std::max(person.danger[k] - calm, 0.0f);
            threat.danger = extra > 0.0f ? calm + extra * (review_time() && !person.noticed ? fading(kind) : 1.0f) : calm;
            threat.saved_by = kind.saved_by;
            threat.can_respond = kind.can_respond;
            // Сделал шаг, а в остальном всё по-старому: картина в голове от этого не меняется. При пересмотре считаем заново,
            // иначе медленный спад опасности застрял бы на месте.
            const Threat* old = person.before[k];
            if (old && !review_time() && !person.noticed && old->confidence == threat.confidence && angle_between(old->direction, threat.direction) < n_.same_direction &&
                std::abs(old->direction_error_rad - threat.direction_error_rad) < n_.same_direction && std::abs(old->danger - threat.danger) < n_.same_danger) {
                return *old;
            }
            return threat;
        }

        KnowledgeResult finish() {
            KnowledgeResult result;
            Knowledge& known = result.knowledge;
            known.next_contact_id = in_.previous.next_contact_id;
            known.familiar = in_.previous.familiar;
            known.tripwires = std::move(wires_);
            // Кто не попал в полный список угроз, весил не больше последней из них. Его возвращение в список не новость.
            float unlisted = 0.0f;
            if (!in_.previous.threats.empty() && in_.previous.threats.size() >= n_.threats) {
                unlisted = weight(*std::min_element(in_.previous.threats.begin(), in_.previous.threats.end(),
                                                    [](const Threat& a, const Threat& b) { return weight(a) < weight(b); }));
            }
            std::vector<Loose> all;
            for (Remembered& person : people_) {
                if (person.is_new) person.contact.id = known.next_contact_id++;
                known.contacts.push_back(person.contact);
                if (person.contact.side == in_.side || !in_action(person.contact)) continue;
                for (std::size_t k = 0; k < m_.persons_.size(); ++k) all.push_back({threat_from(person, k), person.before[k] ? weight(*person.before[k]) : person.is_new ? 0.0f : unlisted});
            }
            for (Loose& loose : loose_) all.push_back(std::move(loose));
            keep_best(all, n_.threats, [](const Loose&) { return true; }, [](const Loose& l) { return weight(l.threat); });
            result.sharp_danger = incoming_;
            for (Loose& loose : all) {
                result.sharp_danger = result.sharp_danger || weight(loose.threat) - loose.before >= n_.sharp_rise;
                known.threats.push_back(std::move(loose.threat));
            }
            // Где прошёл, то и знает.
            const auto knows = [&](const FamiliarArea& area) {
                const Vec3 way = area.center - here_;
                return std::hypot(way.x, way.y) <= area.radius_m;
            };
            if (std::none_of(known.familiar.begin(), known.familiar.end(), knows)) known.familiar.push_back({here_, n_.familiar_radius_m});
            return result;
        }

        const Memory& m_;
        const Numbers& n_;
        const KnowledgeInput& in_;
        Vec3 here_;
        Tick period_;
        std::vector<Remembered> people_;
        std::vector<Loose> loose_;
        bool incoming_ = false;
        std::vector<Tripwire> wires_ = in_.previous.tripwires;
    };

    Numbers n_;
    std::vector<WeaponKind> weapons_;
    std::vector<Kind> kinds_;
    std::vector<std::size_t> persons_;  // какие из kinds_ исходят от человека
};

}  // namespace

std::unique_ptr<KnowledgePart> make_knowledge(const Catalog& catalog, const ParameterTable& numbers) {
    return std::make_unique<Memory>(catalog, numbers);
}

}  // namespace callsign
