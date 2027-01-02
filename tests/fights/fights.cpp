#include "fights.hpp"

#include <algorithm>
#include <atomic>
#include <charconv>
#include <exception>
#include <fstream>
#include <mutex>
#include <optional>
#include <set>
#include <stdexcept>
#include <string_view>
#include <thread>
#include <utility>
#include <variant>

#include "callsign/app/assemble.hpp"
#include "callsign/loop/battle.hpp"
#include "setups.hpp"

namespace callsign::fights {
namespace {

constexpr long steps_per_second = 20;
constexpr long quiet_steps = 180 * steps_per_second;
constexpr long most_steps = 45 * 60 * steps_per_second;

constexpr std::string_view header =
    "бой,отпечаток,секунд до последнего выстрела,выстрелов,наших ранено или выбыло,наших выбыло,наших убито,"
    "чужих ранено или выбыло,чужих выбыло,чужих убито,попаданий наших по своим,попаданий чужих по своим,"
    "перевязок у наших,перевязок у чужих";

// Эту программу собирают и со старыми версиями ядра, а в них отделений ещё нет.
template <class Setup>
void give_squads(Setup& setup) {
    if constexpr (requires { form_squads(setup); }) form_squads(setup);
    else throw std::runtime_error("в этой версии отделений ещё нет");
}

bool is_ours(const Body& body) { return body.side == Side::Ours; }

std::string line_of(const Fight& fight) {
    std::string line = std::to_string(fight.seed) + "," + std::to_string(fight.digest);
    for (const long value : fight.values) line += "," + std::to_string(value);
    return line;
}

template <class Number>
bool take(std::string_view& rest, Number& number) {
    const auto [end, error] = std::from_chars(rest.data(), rest.data() + rest.size(), number);
    if (error != std::errc{}) return false;
    rest.remove_prefix(static_cast<std::size_t>(end - rest.data()));
    return true;
}

std::optional<Fight> fight_of(std::string_view line) {
    Fight fight;
    const auto comma = [&] {
        if (line.empty() || line.front() != ',') return false;
        line.remove_prefix(1);
        return true;
    };
    if (!take(line, fight.seed) || !comma() || !take(line, fight.digest)) return std::nullopt;
    for (long& value : fight.values) {
        if (!comma() || !take(line, value)) return std::nullopt;
    }
    return line.empty() ? std::optional(fight) : std::nullopt;
}

}  // namespace

Tally::Tally(std::span<const Body> bodies) : last_(bodies.begin(), bodies.end()), hurt_(bodies.size(), false) {}

void Tally::see(std::span<const Body> bodies, std::span<const Event> events) {
    ++step_;
    for (const Event& event : events) {
        if (std::holds_alternative<ShotFired>(event.body)) {
            ++fight_[Value::Shots];
            last_shot_ = step_;
        } else if (const auto* aid = std::get_if<SelfAid>(&event.body)) {
            ++fight_[is_ours(last_[aid->target.value]) ? Value::OursBandaged : Value::TheirsBandaged];
        } else if (const auto* hit = std::get_if<Hit>(&event.body)) {
            const Body& target = last_[hit->target.value];
            if (target.condition == Condition::Dead) continue;
            hurt_[hit->target.value] = true;
            if (!event.cause || *event.cause == hit->target) continue;
            const Body& shooter = last_[event.cause->value];
            if (shooter.side == target.side) ++fight_[is_ours(shooter) ? Value::OursHitOwn : Value::TheirsHitOwn];
        }
    }
    last_.assign(bodies.begin(), bodies.end());
}

bool Tally::over() const {
    const auto standing = [&](Side side) {
        return std::any_of(last_.begin(), last_.end(), [&](const Body& b) { return b.side == side && b.condition == Condition::Active; });
    };
    return step_ >= most_steps || (last_shot_ > 0 && step_ - last_shot_ >= quiet_steps) || !standing(Side::Ours) || !standing(Side::Theirs);
}

Fight Tally::result() const {
    Fight fight = fight_;
    fight[Value::Seconds] = last_shot_ / steps_per_second;
    for (std::size_t i = 0; i < last_.size(); ++i) {
        const bool ours = is_ours(last_[i]), out = last_[i].condition != Condition::Active;
        fight[ours ? Value::OursHurt : Value::TheirsHurt] += out || hurt_[i];
        fight[ours ? Value::OursOut : Value::TheirsOut] += out;
        fight[ours ? Value::OursDead : Value::TheirsDead] += last_[i].condition == Condition::Dead;
    }
    return fight;
}

Fight play(std::uint64_t seed, const std::filesystem::path& data_dir, bool squads) {
    const Catalog catalog = make_data_loader()->load_catalog(data_dir);
    live::Wish wish;
    wish.seed = seed;
    BattleSetup setup = live::make_setup(wish, catalog, data_dir);
    if (squads) give_squads(setup);
    Parts parts = assemble_parts({setup.map, catalog, data_dir, {}});
    Battle battle(std::move(setup), std::move(parts), catalog, {});
    Tally tally(battle.bodies());
    while (!tally.over()) {
        battle.step();
        tally.see(battle.bodies(), battle.events());
    }
    Fight fight = tally.result();
    fight.seed = seed;
    fight.digest = battle.digest();
    return fight;
}

std::vector<Fight> load(const std::filesystem::path& file) {
    std::vector<Fight> fights;
    std::ifstream in(file);
    for (std::string line; std::getline(in, line) && !in.eof();) {  // нет конца строки: последнее число могло оборваться
        if (const auto fight = fight_of(line)) fights.push_back(*fight);
    }
    std::sort(fights.begin(), fights.end(), [](const Fight& a, const Fight& b) { return a.seed < b.seed; });
    return fights;
}

void fill(const std::filesystem::path& file, std::uint64_t count, unsigned threads, const std::function<Fight(std::uint64_t)>& play,
          const std::function<void(std::uint64_t, std::uint64_t)>& progress) {
    std::set<std::uint64_t> ready;
    const std::vector<Fight> before = load(file);
    {  // Заново, чтобы оборванная строка не склеилась с новой.
        const std::filesystem::path fresh = file.string() + ".new";
        std::ofstream out(fresh);
        out << header << '\n';
        for (const Fight& fight : before) {
            if (ready.insert(fight.seed).second) out << line_of(fight) << '\n';
        }
        out.close();
        if (!out) throw std::runtime_error("не пишется " + fresh.string());
        std::filesystem::rename(fresh, file);
    }
    std::ofstream out(file, std::ios::app);
    std::vector<std::uint64_t> missing;
    for (std::uint64_t seed = 1; seed <= count; ++seed) {
        if (!ready.contains(seed)) missing.push_back(seed);
    }

    std::atomic<std::size_t> next = 0;
    std::mutex mutex;
    std::exception_ptr failure;
    std::uint64_t done = count - missing.size();
    const auto work = [&] {
        for (std::size_t i = next++; i < missing.size(); i = next++) {
            try {
                const Fight fight = play(missing[i]);
                const std::lock_guard lock(mutex);
                if (!(out << line_of(fight) << '\n' << std::flush)) throw std::runtime_error("не пишется " + file.string());
                ++done;
                if (progress) progress(done, count);
            } catch (...) {
                const std::lock_guard lock(mutex);
                if (!failure) failure = std::current_exception();
                next = missing.size();
            }
        }
    };
    std::vector<std::thread> workers;
    for (unsigned i = 0; i < std::max(threads, 1u); ++i) workers.emplace_back(work);
    for (std::thread& worker : workers) worker.join();
    if (failure) std::rethrow_exception(failure);
    if (!out) throw std::runtime_error("не пишется " + file.string());
}

}  // namespace callsign::fights
