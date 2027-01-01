#pragma once

#include <cstdint>
#include <filesystem>
#include <memory>
#include <mutex>
#include <string>

#include "callsign/loop/battle.hpp"
#include "callsign/viewer/viewer.hpp"
#include "server.hpp"
#include "setups.hpp"

namespace callsign::live {

// Один бой и страница, которая его показывает. Бой шагает, только когда страница просит продолжение.
// Отвечать можно из разных потоков: бой считает один, остальные ждут.
class Room {
public:
    // keep: папка, куда писать каждый бой для просмотрщика. Пусто: не писать.
    Room(std::filesystem::path data_dir, unsigned threads, std::filesystem::path keep = {});

    // /        выбор боя
    // /start   начать бой, прежний забыть
    // /battle  страница боя с этого мига; страница, открытая раньше, продолжения больше не получит
    // /next    продолжение: page пропуск страницы, until до какого шага считать
    Answer answer(const Request& request);

private:
    Answer start(const Request& request);
    Answer page();
    Answer next(const Request& request);
    void step();

    std::filesystem::path data_dir_;
    unsigned threads_;
    std::filesystem::path keep_;
    Catalog catalog_;
    std::mutex mutex_;
    std::unique_ptr<Battle> battle_;
    std::unique_ptr<viewer::LiveFilm> film_;
    std::string live_;  // пропуск последней открытой страницы
    std::uint64_t pages_ = 0;
    viewer::StepTimes times_;
    int after_end_ = 0;  // сколько шагов прошло с тех пор, как у стороны никого не осталось
};

}  // namespace callsign::live
