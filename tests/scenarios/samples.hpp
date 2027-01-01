#pragma once

#include <functional>
#include <string>
#include <vector>

#include "scenario.hpp"

// Проверка самих ожиданий, без частей ядра. Для каждого сценария здесь записан боец-образец,
// который проходит все правила, и нарушения: каждое должно ломать именно своё правило.
// Это не поведение игры, а разыгранная по секундам сценка.
namespace scenarios {

struct Cue {
    const Scene& scene;
    const std::string& scene_case;
    const std::string& fighter;
    double t = 0.0;
    Tick tick = 0;
    bool every(Tick period) const { return tick % period == 0; }
    bool between(double from, double to) const { return t >= from && t < to; }
};

using Play = std::function<void(const Cue& cue, Moment& m)>;

struct Violation {
    std::string rule;  // текст правила, которое должно сломаться
    Play spoil;        // что меняется в шаге образца
};

// Поведение не как у образца, но разрешённое. Сценарий обязан пройти.
struct Variation {
    std::string what;
    Play change;
};

struct Sample {
    Scenario scenario;
    Play ideal;
    std::vector<Violation> violations;
    std::vector<Variation> accepted;
};

std::vector<Sample> all_samples();

// spoil может быть пустым.
Report perform(const Sample& sample, const Play& spoil);

}  // namespace scenarios
