#pragma once

#include <array>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

#include "../scenarios/scene.hpp"

// Два бойца рядом под одним и тем же обстрелом.
namespace pair {

using namespace callsign;

inline constexpr double kQuiet = 5.0;      // до этой секунды тихо
inline constexpr double kCeaseFire = 35.0;  // после этой секунды снова тихо
inline constexpr double kEnd = 90.0;

struct Duo {
    std::array<std::string, 2> names;
    bool same_experience = false;  // опыт у обоих средний. Остаются характер, накопленный стресс и доверие к командиру
};

// Один шаг одного бойца.
struct Look {
    bool covered = false;  // голова не выше бруствера
    int shots = 0;
    int near_misses = 0;
    float suppression = 0.0f;
    float fear = 0.0f;
    ActionKind doing = ActionKind::Wait;
};

struct Outcome {
    std::array<std::vector<Look>, 2> people;          // looks[n] это шаг n + 1
    std::array<std::vector<Decision>, 2> after;       // что решали, когда обстрел кончился
    std::array<std::vector<Tick>, 2> incoming;        // когда стрелял манекен напротив
    std::uint64_t digest = 0;
};

// Бойцы 0 и 1 это пара, 2 и 3 манекены-стрелки напротив них. Левая и правая половина сцены одинаковы, сдвиг 5 м.
scenarios::Scene make_duo(const Duo& duo, std::uint64_t seed);

// Пули манекенов летят в заранее назначенные места по расписанию и не зависят от того, что делает боец.
Outcome play(const Duo& duo, std::uint64_t seed, const std::filesystem::path& record_file = {});

inline constexpr std::size_t kKinds = static_cast<std::size_t>(ActionKind::BandageSelf) + 1;

inline constexpr std::size_t kArguments = static_cast<std::size_t>(Argument::Cover) + 1;

// Средние по многим боям. Первый из пары стоит то слева, то справа, чтобы место не сошло за характер.
struct Habits {
    std::array<double, kKinds> seconds{};  // сколько занимало каждое дело за бой
    double exposed_under_fire_s = 0.0;
    double exposed_after_s = 0.0;
    double shots = 0.0;            // с первой пули противника
    double hidden_after_s = 0.0;   // от конца обстрела до первого взгляда через бруствер
    double suppression_after = 0.0;
    double fear_after = 0.0;
    // Доводы за стрельбу и против неё после обстрела, в среднем на решение, где боец её рассматривал.
    std::array<double, kArguments> shoot_arguments{};
};
struct Comparison {
    std::array<Habits, 2> people;
    // Разница распорядков внутри одного боя, в среднем по боям. Случай в ней остаётся.
    double within_battle = 0.0;
    // Разница средних распорядков. Случай при усреднении гасится, остаётся то, что у людей разное всегда.
    double difference() const;
};
// Распорядок это сколько времени заняло каждое дело. 0: одинаково, 1: ни одного общего дела.
// Кто из двоих чем занят в одно и то же мгновение, здесь не сравнивается.
Comparison compare(const Duo& duo, int battles);

}  // namespace pair
