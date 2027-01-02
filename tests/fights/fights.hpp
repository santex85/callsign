#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <span>
#include <string>
#include <vector>

#include "callsign/contracts/event.hpp"
#include "callsign/contracts/fighter.hpp"

namespace callsign::fights {

// Что считаем в каждом бою. Порядок и названия те же в файле с итогами.
enum class Value : std::uint8_t {
    Seconds,        // до последнего выстрела
    Shots,
    OursHurt,       // хотя бы раз ранены, вместе с выбывшими
    OursOut,        // тяжело ранены или убиты
    OursDead,
    TheirsHurt,
    TheirsOut,
    TheirsDead,
    OursHitOwn,     // попадания в ещё живых своих, себя не считаем
    TheirsHitOwn,
    OursBandaged,   // законченные перевязки
    TheirsBandaged,
};
inline constexpr std::size_t value_count = 12;

struct Fight {
    std::uint64_t seed = 0;
    std::uint64_t digest = 0;  // одинаковый отпечаток: бой тот же шаг в шаг
    std::array<long, value_count> values{};
    long operator[](Value v) const { return values[static_cast<std::size_t>(v)]; }
    long& operator[](Value v) { return values[static_cast<std::size_t>(v)]; }
};

// Счёт одного боя. see зовут после каждого шага.
class Tally {
public:
    explicit Tally(std::span<const Body> bodies);
    void see(std::span<const Body> bodies, std::span<const Event> events);
    // Сторона выбыла целиком, три минуты никто не стреляет или прошло 45 минут.
    bool over() const;
    Fight result() const;

private:
    std::vector<Body> last_;  // какими были после прошлого шага
    std::vector<bool> hurt_;
    Fight fight_;
    long step_ = 0;
    long last_shot_ = 0;
};

// Полный бой 8 на 12 на карте прототипа, числа из data_dir. Без отделений каждый действует сам по приказу, данному до боя.
Fight play(std::uint64_t seed, const std::filesystem::path& data_dir, bool squads);

// Итоги в файле: строка на бой. Оборванную строку пропускает: её бой посчитают заново.
std::vector<Fight> load(const std::filesystem::path& file);

// Досчитывает в файл бои с номерами 1..count, которых там нет. Каждый бой пишет сразу, поэтому прерванный счёт не пропадает.
void fill(const std::filesystem::path& file, std::uint64_t count, unsigned threads, const std::function<Fight(std::uint64_t)>& play,
          const std::function<void(std::uint64_t done, std::uint64_t count)>& progress = {});

}  // namespace callsign::fights
