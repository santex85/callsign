#pragma once

#include <functional>
#include <optional>
#include <string>
#include <vector>

#include "callsign/contracts/parts.hpp"
#include "scene.hpp"

namespace scenarios {

// Один шаг глазами наблюдателя: он видит и правду, и голову бойца.
struct Moment {
    Clock clock;
    Body self;
    Mind mind;
    std::vector<Body> puppets;
    std::vector<Event> events;
    std::optional<Decision> decision;  // решение бойца на этом шаге

    double t() const { return clock.seconds(); }
    // В панике и оцепенении боец может нарушить почти всё, поэтому запреты действуют только до срыва.
    bool in_control() const {
        return self.condition == Condition::Active && mind.state.fear_stage != FearStage::Apathetic;
    }
    bool under_way(ActionKind kind) const {
        return mind.activity.phase == ActionPhase::Running && mind.activity.action.kind == kind;
    }
    float speed() const { return length(self.velocity); }
    int shots() const;  // сколько выстрелов сделал боец
    int hits() const;   // сколько раз попал по манекенам
    bool near_miss(float within_m) const;
    const Explosion* own_explosion(WeaponId weapon) const;
};

struct Run {
    std::string scene_case;
    std::string fighter;
    std::uint64_t seed = 0;
    Scene scene;
    std::vector<Moment> moments;  // moments[0] это начало

    double end() const { return moments.back().t(); }
    const Moment& at(double t) const;
    bool covered(const Moment& m) const { return scene.covered(m.self.pose); }

    template <class Test>
    std::optional<double> first(double from, Test&& test) const {
        for (const Moment& m : moments) {
            if (m.t() >= from && test(m)) return m.t();
        }
        return std::nullopt;
    }
    template <class Test>
    bool any(double from, double to, Test&& test) const {
        const auto found = first(from, test);
        return found && *found <= to;
    }
    // Самый долгий непрерывный отрезок, в секундах.
    template <class Test>
    double longest(double from, double to, Test&& test) const {
        double best = 0.0, current = 0.0;
        for (const Moment& m : moments) {
            if (m.t() < from || m.t() > to) continue;
            current = test(m) ? current + 1.0 / kTicksPerSecond : 0.0;
            if (current > best) best = current;
        }
        return best;
    }
    template <class Value>
    double sum(double from, double to, Value&& value) const {
        double total = 0.0;
        for (const Moment& m : moments) {
            if (m.t() >= from && m.t() <= to) total += value(m);
        }
        return total;
    }
    double mean_fear(double from, double to) const;
    int shots(double from, double to) const;
    int hits(double from, double to) const;
};

using PartsFactory = std::function<Parts(const BattleSetup& setup, const Catalog& catalog)>;

// Проигрывает сцену на частях ядра. Манекены подменяют себе решение и действия.
Run play(Scene scene, const Catalog& catalog, const PartsFactory& make_parts);

}  // namespace scenarios
