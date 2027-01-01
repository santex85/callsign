#pragma once

#include <cstdint>
#include <map>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#include "callsign/contracts/body_shape.hpp"
#include "callsign/contracts/threat.hpp"

namespace callsign {

// Откуда взято число. Без пометки число не загружается.
enum class Provenance : std::uint8_t { Source, Provisional, DesignDecision };

struct Parameter {
    double value = 0.0;
    double min = 0.0;
    double max = 0.0;
    Provenance provenance = Provenance::Provisional;
    std::string note;  // ссылка на источник или пояснение
};

class ParameterTable {
public:
    void set(std::string name, Parameter parameter) { values_[std::move(name)] = std::move(parameter); }

    bool contains(std::string_view name) const { return values_.find(name) != values_.end(); }

    // Незаданное число это ошибка, а не ноль.
    const Parameter& at(std::string_view name) const {
        const auto found = values_.find(name);
        if (found == values_.end()) throw std::out_of_range("нет параметра: " + std::string(name));
        return found->second;
    }

    const std::map<std::string, Parameter, std::less<>>& all() const { return values_; }

private:
    std::map<std::string, Parameter, std::less<>> values_;
};

enum class WeaponKind : std::uint8_t { SmallArm, Grenade, Mortar };

// Числа лежат в таблице, чтобы новое число не меняло общий тип.
struct WeaponType {
    std::string name;
    WeaponKind kind = WeaponKind::SmallArm;
    ParameterTable numbers;
};

struct ThreatType {
    std::string name;
    std::vector<Protection> saved_by;
    CanRespond can_respond = CanRespond::No;
    ParameterTable numbers;
};

// Осветительная мина. Числа: burn_time_s, descent_mps, intensity_cd, burst_height_m.
struct FlareType {
    std::string name;
    ParameterTable numbers;
};

struct Catalog {
    std::vector<WeaponType> weapons;
    std::vector<ThreatType> threats;
    BodyShapes body;
    std::vector<FlareType> flares;
};

}  // namespace callsign
