#include "room.hpp"

#include <algorithm>
#include <charconv>
#include <chrono>
#include <random>
#include <span>
#include <sstream>
#include <stdexcept>

#include "callsign/app/assemble.hpp"
#include "start_page.hpp"

namespace callsign::live {
namespace {

constexpr int ticks_after_end = 60;  // три секунды, чтобы увидеть, чем кончилось
constexpr auto longest_answer = std::chrono::milliseconds(150);  // не успели: отдаём, что есть, страница попросит ещё

std::uint64_t number(const Request& request, const char* name, const char* title) {
    const std::string text = request.value(name);
    std::uint64_t value = 0;
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
    if (error != std::errc{} || end != text.data() + text.size()) throw std::invalid_argument(std::string(title) + ": нужно целое число");
    return value;
}

std::uint32_t people(const Request& request, const char* name) {
    return static_cast<std::uint32_t>(std::min<std::uint64_t>(number(request, name, "Сколько бойцов"), 1'000'000));
}

Wish read_wish(const Request& request) {
    Wish wish;
    const std::string place = request.value("place");
    if (place == "prototype") {
        wish.ours = people(request, "ours");
        wish.theirs = people(request, "theirs");
    } else if (place == "copies" || place == "open") {
        wish.place = place == "copies" ? Place::Copies : Place::Open;
        wish.ours = wish.theirs = people(request, "side");
        wish.night = request.value("light") == "night";
    } else {
        throw std::invalid_argument("Не выбрана карта");
    }
    // Сам бой случайность часов не берёт: она здесь только для того, чтобы каждый новый бой был другим.
    wish.seed = request.value("seed").empty() ? std::random_device{}() % 999'999 + 1 : number(request, "seed", "Номер боя");
    return wish;
}

template <class Kind>
Kind choice(const Request& request, const char* name, const char* title, Kind last) {
    const std::uint64_t value = number(request, name, title);
    if (value > static_cast<std::uint64_t>(last)) throw std::invalid_argument(std::string(title) + ": такого нет");
    return static_cast<Kind>(value);
}

float metres(const Request& request, const char* name) {
    return static_cast<float>(std::min<std::uint64_t>(number(request, name, "Место приказа"), 1'000'000'000)) / 100.0f;
}

// Номера через запятую. Чужими игрок не командует.
std::vector<FighterId> read_own(const std::string& text, std::span<const Body> bodies) {
    std::vector<FighterId> who;
    std::istringstream list(text);
    for (std::string word; std::getline(list, word, ',');) {
        std::uint32_t id = 0;
        const auto [end, error] = std::from_chars(word.data(), word.data() + word.size(), id);
        if (error != std::errc{} || end != word.data() + word.size() || id >= bodies.size()) throw std::invalid_argument("Кому приказ: такого бойца нет");
        if (bodies[id].side != Side::Ours) throw std::invalid_argument("Кому приказ: это не твой боец");
        if (std::ranges::find(who, FighterId{id}) == who.end()) who.push_back({id});
    }
    if (who.empty()) throw std::invalid_argument("Кому приказ: никто не выбран");
    return who;
}

}  // namespace

Room::Room(std::filesystem::path data_dir, unsigned threads, std::filesystem::path keep)
    : data_dir_(std::move(data_dir)), threads_(threads), keep_(std::move(keep)), catalog_(make_data_loader()->load_catalog(data_dir_)) {}

Answer Room::answer(const Request& request) {
    const std::lock_guard lock(mutex_);
    try {
        if (request.method == "GET" && request.path == "/") return {200, html, std::string(start_html()), {}};
        if (request.method == "POST" && request.path == "/start") return start(read_wish(request));
        if (request.method == "GET" && request.path == "/battle") return page();
        if (request.method == "GET" && request.path == "/next") return next(request);
        if (request.method == "POST" && request.path == "/order") return order(request);
        if (request.method == "POST" && request.path == "/repeat") return repeat(request);
        return {404, plain, "Такой страницы нет", {}};
    } catch (const std::invalid_argument& error) {
        return {400, plain, std::string(error.what()) + ". Вернись назад и поправь.", {}};
    } catch (const std::exception& error) {
        return {500, plain, error.what(), {}};
    }
}

Answer Room::start(const Wish& wish) {
    BattleSetup setup = make_setup(wish, catalog_, data_dir_);
    auto film = std::make_unique<viewer::LiveFilm>(setup, catalog_, title_of(wish));
    if (battle_) battle_->finish();
    battle_.reset();  // прежний бой держит свои потоки и свою запись
    Parts parts = assemble_parts({setup.map, catalog_, data_dir_, keep_.empty() ? keep_ : keep_ / file_name_of(wish)});
    LoopSettings settings;
    settings.threads = threads_;
    battle_ = std::make_unique<Battle>(std::move(setup), std::move(parts), catalog_, settings);
    film_ = std::move(film);
    wish_ = wish;
    said_.clear();
    to_repeat_.clear();
    live_.clear();
    after_end_ = 0;
    times_ = {};
    times_.threads = battle_->threads();
    film_->add({battle_->clock(), battle_->bodies(), battle_->minds(), battle_->projectiles().flying, battle_->events(), battle_->decisions()});
    return {303, plain, "", "/battle"};
}

Answer Room::page() {
    if (!battle_) return {303, plain, "", "/"};
    live_ = std::to_string(++pages_) + "-" + std::to_string(std::random_device{}());
    std::ostringstream out;
    film_->write_page(live_, out);
    return {200, html, std::move(out).str(), {}};
}

bool Room::is_last_page(const Request& request) const { return battle_ && !live_.empty() && request.value("page") == live_; }

Answer Room::next(const Request& request) {
    if (!is_last_page(request)) return {409, plain, "Это уже не последняя страница боя", {}};
    const auto until = static_cast<Tick>(std::min<std::uint64_t>(number(request, "until", "until"), 1'000'000'000));
    const auto started = std::chrono::steady_clock::now();
    while (after_end_ < ticks_after_end && battle_->clock().tick < until && std::chrono::steady_clock::now() - started < longest_answer) step();
    const bool over = after_end_ >= ticks_after_end;
    if (over) battle_->finish();
    std::ostringstream out;
    film_->write_part(over, times_, out);
    return {200, json, std::move(out).str(), {}};
}

Answer Room::order(const Request& request) {
    if (!is_last_page(request)) return {409, plain, "Это уже не последняя страница боя", {}};
    if (after_end_ >= ticks_after_end) return {409, plain, "Бой уже окончен", {}};
    PlayerAsked wish;
    wish.kind = choice(request, "kind", "Приказ", OrderKind::Withdraw);
    wish.risk = choice(request, "risk", "Предел риска", RiskLimit::AtAnyCost);
    wish.place = {metres(request, "x"), metres(request, "y"), 0.0f};
    const std::vector<FighterId> who = read_own(request.value("who"), battle_->bodies());
    for (const FighterId id : who) {
        wish.target = id;
        ask(wish);
    }
    to_repeat_.clear();  // вмешался сам: дальше командует он, а не прошлый раз
    return {200, json, "{\"tick\":" + std::to_string(battle_->clock().tick) + "}", {}};
}

Answer Room::repeat(const Request& request) {
    if (!is_last_page(request)) return {409, plain, "Это уже не последняя страница боя", {}};
    std::vector<Said> said = said_;
    said.insert(said.end(), to_repeat_.begin(), to_repeat_.end());
    const Answer answer = start(Wish(wish_));
    to_repeat_ = std::move(said);
    return answer;
}

void Room::ask(const PlayerAsked& wish) {
    battle_->ask(wish);
    said_.push_back({battle_->clock().tick, wish});
}

void Room::step() {
    while (!to_repeat_.empty() && to_repeat_.front().after <= battle_->clock().tick) {
        ask(to_repeat_.front().wish);
        to_repeat_.erase(to_repeat_.begin());
    }
    using Time = std::chrono::steady_clock;
    const auto started = Time::now();
    battle_->step();
    const std::int64_t us = std::chrono::duration_cast<std::chrono::microseconds>(Time::now() - started).count();
    ++times_.steps;
    times_.total_us += us;
    if (us > times_.longest_us) {
        times_.longest_us = us;
        times_.longest_tick = battle_->clock().tick;
    }
    if (us * battle_->clock().ticks_per_second > 1'000'000) ++times_.late;
    film_->add({battle_->clock(), battle_->bodies(), battle_->minds(), battle_->projectiles().flying, battle_->events(), battle_->decisions()});
    bool standing[2] = {false, false};
    for (const Body& body : battle_->bodies()) {
        if (body.condition == Condition::Active) standing[static_cast<int>(body.side)] = true;
    }
    if (!standing[0] || !standing[1]) ++after_end_;
}

}  // namespace callsign::live
