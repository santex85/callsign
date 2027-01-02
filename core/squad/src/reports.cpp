#include "reports.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <string>
#include <utility>

#include "callsign/contracts/formulas.hpp"

namespace callsign {

float flat_distance(Vec3 a, Vec3 b) { return std::hypot(a.x - b.x, a.y - b.y); }

const Contact* contact_of(const Knowledge& knowledge, FighterId id) {
    const auto found = std::ranges::find_if(knowledge.contacts, [&](const Contact& c) { return c.subject == id; });
    return found == knowledge.contacts.end() ? nullptr : &*found;
}

// Кто командует, по мнению бойца. Командир замолчал надолго: считает, что того больше нет, и ждёт голоса следующего.
std::optional<FighterId> commander_of(const ReportNumbers& numbers, const CommandInput& input) {
    const float quiet_s = input.voice_at < 0 ? 0.0f : static_cast<float>(input.clock.tick - input.voice_at) * input.clock.dt();
    const bool listens = input.squad.task.kind == OrderKind::Take || input.squad.rally;
    int silent = listens && quiet_s > numbers.silence_s ? 1 + static_cast<int>((quiet_s - numbers.silence_s) / numbers.heir_s) : 0;
    for (const FighterId id : input.squad.members) {
        if (id == input.self.id) return id;
        const Contact* senior = contact_of(input.knowledge, id);
        if (senior && senior->condition && *senior->condition != Condition::Active) continue;
        if (silent > 0) --silent;
        else return id;
    }
    return std::nullopt;
}

ReportNumbers::ReportNumbers(const ParameterTable& table) {
    const auto read = [&](const char* name, float& into, float min, float max) {
        into = static_cast<float>(table.at(name).value);
        if (!(into >= min && into <= max)) throw std::invalid_argument(std::string("доклад: не подходит ") + name);
    };
    read("voice_m", voice_m, 0.1f, 1000.0f);
    read("silence_s", silence_s, 1.0f, 3600.0f);
    read("heir_s", heir_s, 1.0f, 3600.0f);
    read("say_s", say_s, 0.0f, 3600.0f);
    read("trait_spread", trait_spread, 1.0f, 10.0f);
    read("report_fresh_s", fresh_s, 0.1f, 3600.0f);
    read("report_moved_m", moved_m, 0.1f, 1000.0f);
    read("report_moved_s", moved_s, 0.1f, 3600.0f);
    read("report_again_s", again_s, 0.1f, 3600.0f);
    read("low_ammo_share", low_ammo_share, 0.0f, 1.0f);
    read("noise_m", noise_m, 0.1f, 1000.0f);
    read("noise_error_m", noise_error_m, 0.1f, 1000.0f);
}

namespace {

class Reporter {
public:
    Reporter(const ReportNumbers& numbers, const CommandInput& input, FighterId commander, Spoken& spoken)
        : n_(numbers), in_(input), commander_(commander), spoken_(spoken) {}

    std::vector<ReportGiven> run() {
        spoken_ = in_.plan.spoken;
        watch_enemies();
        watch_self();
        watch_place();
        if (in_.state.fear_stage == FearStage::Apathetic || !may_hear()) return {};
        if (const Contact* fallen = unsaid_fallen()) return {about_fallen(*fallen)};
        if (const Tripwire* wire = unsaid_wire()) return {about_wire(*wire)};
        // Новый враг важнее всего, потом о себе, потом поправки и повторы.
        if (Spoken::Enemy* enemy = nearest(true)) return {about_enemy(*enemy)};
        if (due(spoken_.wound)) return {about_self(ReportKind::Wounded, spoken_.wound)};
        if (due(spoken_.ammo)) return {about_self(ReportKind::LowAmmo, spoken_.ammo)};
        if (due(spoken_.in_place)) return {about_self(ReportKind::InPlace, spoken_.in_place)};
        if (Spoken::Enemy* enemy = nearest(false)) return {about_enemy(*enemy)};
        return {};
    }

private:
    float past_s(Tick since) const { return static_cast<float>(in_.clock.tick - since) * in_.clock.dt(); }

    // Кричать тому, кто далеко или неизвестно где, боец не станет: скажет, когда окажется рядом.
    bool may_hear() const {
        if (in_.squad.radio) return true;
        const Contact* commander = contact_of(in_.knowledge, commander_);
        return commander && flat_distance(commander->last_position, in_.self.pose.position) <= n_.voice_m;
    }

    // Шум рядом, и там точно не свой: кто это, не знает, но сказать надо.
    bool is_noise(const Contact& c) const {
        if (!in_.squad.radio || c.subject || c.side == in_.self.side || c.condition.value_or(Condition::Active) != Condition::Active) return false;
        if (c.position_error_m > n_.noise_error_m || flat_distance(c.last_position, in_.self.pose.position) > n_.noise_m * factor(outlook(in_.character, in_.state).grasp, n_.trait_spread)) return false;  // новичок сомневается и молчит
        return past_s(c.last_noticed) <= n_.fresh_s && std::ranges::none_of(in_.knowledge.contacts, [&](const Contact& own) {
            return own.side == in_.self.side && flat_distance(own.last_position, c.last_position) <= own.position_error_m + c.position_error_m;
        });
    }

    // Что видел сам и только что, если понял, что это враг, и близкий шум.
    bool worth_telling(const Contact& c) const {
        return is_noise(c) || is_seen_enemy(c);
    }

    bool is_seen_enemy(const Contact& c) const {
        return c.subject && c.side && *c.side != in_.self.side && c.condition.value_or(Condition::Active) == Condition::Active &&
               past_s(c.last_noticed) <= n_.fresh_s;
    }

    const Contact* contact(const Spoken::Enemy& enemy) const {
        const auto found = std::ranges::find(in_.knowledge.contacts, enemy.contact, &Contact::id);
        return found == in_.knowledge.contacts.end() ? nullptr : &*found;
    }

    void watch_enemies() {
        // О ком забыл, того при новой встрече доложит заново.
        std::erase_if(spoken_.enemies, [&](const Spoken::Enemy& e) { return !contact(e); });
        for (const Contact& c : in_.knowledge.contacts) {
            if (!worth_telling(c) || std::ranges::find(spoken_.enemies, c.id, &Spoken::Enemy::contact) != spoken_.enemies.end()) continue;
            spoken_.enemies.push_back({c.id, {in_.clock.tick, -1}, {}});
        }
    }

    void watch_self() {
        const auto wounds = static_cast<std::uint32_t>(in_.state.wounds.size());
        if (wounds > spoken_.wounds) spoken_.wound = {in_.clock.tick, -1};
        spoken_.wounds = wounds;
        const int rounds = in_.self.loadout.rounds_loaded + in_.self.loadout.rounds_spare;
        if (!spoken_.rounds_at_first) spoken_.rounds_at_first = rounds;
        const bool low = static_cast<float>(rounds) < n_.low_ammo_share * static_cast<float>(*spoken_.rounds_at_first);
        if (!low) spoken_.ammo = {};
        else if (spoken_.ammo.noticed < 0) spoken_.ammo = {in_.clock.tick, -1};
    }

    // Дошёл, куда послали: командир с другого места этого не видит.
    void watch_place() {
        const auto me = std::ranges::find(in_.squad.members, in_.self.id) - in_.squad.members.begin();
        if (!in_.squad.radio || in_.plan.told.size() <= static_cast<std::size_t>(me)) return;
        const Order& order = in_.plan.told[static_cast<std::size_t>(me)].order;
        const bool there = order.kind != OrderKind::None && order.kind != OrderKind::Cover && flat_distance(order.place, in_.self.pose.position) <= 1.5f * order.radius_m;  // на шаг дальше тоже пришёл
        if (!there) spoken_.in_place = {};
        else if (spoken_.in_place.noticed < 0 || flat_distance(spoken_.place, order.place) > 1.0f) spoken_.in_place = {in_.clock.tick, -1}, spoken_.place = order.place;
    }

    // Чужая растяжка, о которой ещё никому не сказал.
    const Tripwire* unsaid_wire() const {
        const std::vector<Tripwire>& known = in_.knowledge.tripwires;
        while (in_.squad.radio && spoken_.wires < known.size() && known[spoken_.wires].side == in_.self.side) ++spoken_.wires;
        return in_.squad.radio && spoken_.wires < known.size() ? &known[spoken_.wires] : nullptr;
    }

    // Упавшего видит сам и ещё никому не сказал.
    const Contact* unsaid_fallen() const {
        if (!in_.squad.radio) return nullptr;
        for (const Contact& c : in_.knowledge.contacts) {
            if (!c.subject || !c.condition || *c.condition == Condition::Active || past_s(c.last_noticed) > n_.fresh_s) continue;
            const bool ours = std::ranges::find(in_.squad.members, *c.subject) != in_.squad.members.end();
            if (ours && std::ranges::find(spoken_.fallen, *c.subject) == spoken_.fallen.end()) return &c;
        }
        return nullptr;
    }

    // Пора ли сказать впервые или повторить: вдруг не услышали.
    bool due(const Spoken::Matter& matter) const {
        if (matter.noticed < 0) return false;
        if (matter.said >= 0) return past_s(matter.said) >= n_.again_s;
        return past_s(matter.noticed) >= n_.say_s * factor(outlook(in_.character, in_.state).grasp, 1.0f / n_.trait_spread);
    }

    bool due(const Spoken::Enemy& enemy, const Contact& c) const {
        if (enemy.matter.said >= 0 && c.still_since) return false;  // уже сказал, а тот с тех пор лежит и не шевелится: ничего нового
        if (due(enemy.matter)) return true;
        return enemy.matter.said >= 0 && past_s(enemy.matter.said) >= n_.moved_s && flat_distance(c.last_position, enemy.place) >= n_.moved_m;
    }

    Spoken::Enemy* nearest(bool first_time) {
        Spoken::Enemy* best = nullptr;
        float least_m = 0.0f;
        for (Spoken::Enemy& enemy : spoken_.enemies) {
            const Contact& c = *contact(enemy);
            if ((enemy.matter.said < 0) != first_time || !worth_telling(c) || !due(enemy, c)) continue;
            const float metres = flat_distance(c.last_position, in_.self.pose.position);
            if (best && metres >= least_m) continue;
            best = &enemy;
            least_m = metres;
        }
        return best;
    }

    ReportGiven about_enemy(Spoken::Enemy& enemy) const {
        const Contact& c = *contact(enemy);
        const std::optional<Vec3> before = enemy.matter.said >= 0 ? std::optional(enemy.place) : std::nullopt;
        enemy.matter.said = in_.clock.tick;
        enemy.place = c.last_position;
        return {commander_, in_.self.id, is_seen_enemy(c) ? ReportKind::Enemy : ReportKind::Noise, c.last_position, c.position_error_m, c.confidence, before, in_.self.pose.position, heard_m()};
    }

    ReportGiven about_self(ReportKind kind, Spoken::Matter& matter) const {
        matter.said = in_.clock.tick;
        const Vec3 place = kind == ReportKind::InPlace ? in_.self.pose.position : Vec3{};
        constexpr float said_error_m = 2.0f;  // «я у дерева»: точнее словами не скажешь
        return {commander_, in_.self.id, kind, place, kind == ReportKind::InPlace ? said_error_m : 0.0f, 1.0f, std::nullopt, in_.self.pose.position, heard_m()};
    }

    ReportGiven about_fallen(const Contact& c) {
        spoken_.fallen.push_back(*c.subject);
        return {commander_, in_.self.id, ReportKind::Fallen, c.last_position, c.position_error_m, 1.0f, std::nullopt, in_.self.pose.position, heard_m(), c.subject};
    }

    ReportGiven about_wire(const Tripwire& wire) {
        ++spoken_.wires;
        return {commander_, in_.self.id, ReportKind::Wire, wire.from, 0.0f, 1.0f, std::nullopt, in_.self.pose.position, heard_m(), std::nullopt, wire};
    }

    float heard_m() const { return in_.squad.radio ? radio_m : n_.voice_m; }

    const ReportNumbers& n_;
    const CommandInput& in_;
    FighterId commander_;
    Spoken& spoken_;
};

}  // namespace

std::vector<ReportGiven> report(const ReportNumbers& numbers, const CommandInput& input, FighterId commander, Spoken& spoken) {
    return Reporter(numbers, input, commander, spoken).run();
}

}  // namespace callsign
