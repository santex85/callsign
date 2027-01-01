#pragma once

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "callsign/contracts/parts.hpp"

namespace callsign::scale {

enum class Timed : std::uint8_t { Perception, Knowledge, State, Cover, Decision, Actions, Ballistics, Journal };
inline constexpr std::size_t timed_count = 8;
inline constexpr std::array<const char*, timed_count> timed_names{"зрение и слух", "память",   "состояние",       "укрытия",
                                                                  "решение",       "действия", "пули и взрывы", "журнал"};

// Сколько времени ушло на каждую часть. Части, которые думают в нескольких потоках, складываются по всем потокам.
class PartTimes {
public:
    void add(Timed part, std::int64_t ns) { slots_[static_cast<std::size_t>(part)].ns.fetch_add(ns, std::memory_order_relaxed); }
    // Отдаёт накопленное в миллисекундах и обнуляет.
    std::array<double, timed_count> take_ms();

    void count_cover_search(std::size_t threats) {
        cover_searches_.fetch_add(1, std::memory_order_relaxed);
        cover_threats_.fetch_add(threats, std::memory_order_relaxed);
    }
    std::uint32_t take_cover_searches() { return cover_searches_.exchange(0, std::memory_order_relaxed); }
    std::uint64_t take_cover_threats() { return cover_threats_.exchange(0, std::memory_order_relaxed); }

private:
    struct alignas(128) Slot {  // своя строка кэша у каждой части, 128 байт у процессоров Mac
        std::atomic<std::int64_t> ns{0};
    };
    std::array<Slot, timed_count> slots_;
    alignas(128) std::atomic<std::uint32_t> cover_searches_{0};
    std::atomic<std::uint64_t> cover_threats_{0};
};

// Оборачивает части секундомером. Само ядро об этом не знает, и ход боя не меняется.
// Путь, который ищут сами действия, попадает в «действия»; лучи видимости попадают в ту часть, которая их пускает.
Parts with_timers(Parts parts, PartTimes& times);

// Раз в две секунды пуля ниоткуда пролетает рядом с каждым, кто в строю, в один и тот же шаг: все сразу ищут укрытие.
// Летит туда, где боец стоит сейчас, сверху наискось, чтобы достать и до окопа.
Parts with_volleys(Parts parts, WeaponId weapon);

// Каждое попадание становится пролётом вплотную: бойцы под тем же огнём, но никто не падает.
// Иначе через несколько секунд думать почти некому, и шаг выходит обманчиво быстрым.
Parts without_losses(Parts parts);

// Какие части всё ещё заглушки. Смотрит на имя класса: все заглушки в core/*/stub называются Stub.
std::vector<std::string> stub_names(const Parts& parts);

}  // namespace callsign::scale
