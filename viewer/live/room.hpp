#pragma once

#include <cstdint>
#include <filesystem>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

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
    // /order   игрок велит своим бойцам: page, who номера через запятую, kind приказ, x и y в сантиметрах, risk предел риска
    // /repeat  тот же бой сначала, и те же слова игрока на тех же шагах: page
    Answer answer(const Request& request);

private:
    struct Said {
        Tick after = 0;  // сказано, когда этот шаг уже сосчитан
        PlayerAsked wish;
    };

    Answer start(const Wish& wish);
    Answer page();
    Answer next(const Request& request);
    Answer order(const Request& request);
    Answer repeat(const Request& request);
    bool is_last_page(const Request& request) const;
    void ask(const PlayerAsked& wish);
    void step();

    std::filesystem::path data_dir_;
    unsigned threads_;
    std::filesystem::path keep_;
    Catalog catalog_;
    std::mutex mutex_;
    Wish wish_;
    std::vector<Said> said_;       // что игрок велел в этом бою
    std::vector<Said> to_repeat_;  // что ещё предстоит повторить за ним
    std::unique_ptr<Battle> battle_;
    std::unique_ptr<viewer::LiveFilm> film_;
    std::string live_;  // пропуск последней открытой страницы
    std::uint64_t pages_ = 0;
    viewer::StepTimes times_;
    int after_end_ = 0;  // сколько шагов прошло с тех пор, как у стороны никого не осталось
};

}  // namespace callsign::live
