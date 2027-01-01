#include "room.hpp"

#include <algorithm>
#include <charconv>
#include <chrono>
#include <random>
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

}  // namespace

Room::Room(std::filesystem::path data_dir, unsigned threads, std::filesystem::path keep)
    : data_dir_(std::move(data_dir)), threads_(threads), keep_(std::move(keep)), catalog_(make_data_loader()->load_catalog(data_dir_)) {}

Answer Room::answer(const Request& request) {
    const std::lock_guard lock(mutex_);
    try {
        if (request.method == "GET" && request.path == "/") return {200, html, std::string(start_html()), {}};
        if (request.method == "POST" && request.path == "/start") return start(request);
        if (request.method == "GET" && request.path == "/battle") return page();
        if (request.method == "GET" && request.path == "/next") return next(request);
        return {404, plain, "Такой страницы нет", {}};
    } catch (const std::invalid_argument& error) {
        return {400, plain, std::string(error.what()) + ". Вернись назад и поправь.", {}};
    } catch (const std::exception& error) {
        return {500, plain, error.what(), {}};
    }
}

Answer Room::start(const Request& request) {
    const Wish wish = read_wish(request);
    BattleSetup setup = make_setup(wish, catalog_, data_dir_);
    auto film = std::make_unique<viewer::LiveFilm>(setup, catalog_, title_of(wish));
    if (battle_) battle_->finish();
    battle_.reset();  // прежний бой держит свои потоки и свою запись
    Parts parts = assemble_parts({setup.map, catalog_, data_dir_, keep_.empty() ? keep_ : keep_ / ("boj-" + std::to_string(wish.seed) + ".battle")});
    LoopSettings settings;
    settings.threads = threads_;
    battle_ = std::make_unique<Battle>(std::move(setup), std::move(parts), catalog_, settings);
    film_ = std::move(film);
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

Answer Room::next(const Request& request) {
    if (!battle_ || live_.empty() || request.value("page") != live_) return {409, plain, "Это уже не последняя страница боя", {}};
    const auto until = static_cast<Tick>(std::min<std::uint64_t>(number(request, "until", "until"), 1'000'000'000));
    const auto started = std::chrono::steady_clock::now();
    while (after_end_ < ticks_after_end && battle_->clock().tick < until && std::chrono::steady_clock::now() - started < longest_answer) step();
    const bool over = after_end_ >= ticks_after_end;
    if (over) battle_->finish();
    std::ostringstream out;
    film_->write_part(over, times_, out);
    return {200, json, std::move(out).str(), {}};
}

void Room::step() {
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
