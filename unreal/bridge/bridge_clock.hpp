#pragma once

#include <chrono>
#include <condition_variable>
#include <memory>
#include <mutex>

#include "callsign_bridge.h"

// Часы, по которым мост ведёт бой. Отдельно, чтобы проверки подставляли свои и не зависели от скорости компьютера.
// Зовут их оба потока: и тот, где идёт бой, и тот, что смотрит.
struct BridgeClock {
    using Time = std::chrono::steady_clock;

    virtual ~BridgeClock() = default;
    virtual Time::time_point now() { return Time::now(); }
    // Ждёт своего времени или остановки. true: остановили.
    virtual bool wait(std::condition_variable& wake, std::unique_lock<std::mutex>& lock, Time::time_point due, const bool& stop) {
        return wake.wait_until(lock, due, [&stop] { return stop; });
    }
};

// То же, что open в таблице моста, но с этими часами. Unreal эту функцию не видит.
callsign_battle* open_battle(const callsign_wish& wish, std::unique_ptr<BridgeClock> clock);
