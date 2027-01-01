#pragma once

#include <cstdint>
#include <optional>
#include <vector>

#include "callsign/contracts/ids.hpp"
#include "callsign/contracts/math.hpp"

namespace callsign {

// Что может спасти от угрозы.
enum class Protection : std::uint8_t {
    Parapet,      // бруствер, складка земли
    Trench,       // окоп
    Overhead,     // крыша, перекрытие
    Concealment,  // не видно сверху или со стороны
    StandStill,   // не двигаться
    GoAround,     // обойти
    Smoke,
    Net,
    Jamming,
};

enum class CanRespond : std::uint8_t { No, Rarely, Sometimes, Yes };

// Любая опасность глазами одного бойца. Это его мнение, а не правда о мире.
struct Threat {
    ThreatTypeId type;
    Vec3 direction;                        // единичный вектор от бойца к источнику
    float direction_error_rad = 0.0f;      // насколько неточно направление
    std::optional<Vec3> source;            // где источник, если боец это предполагает
    float confidence = 0.0f;               // 0..1
    std::optional<float> time_to_react_s;  // пусто: боец не знает, сколько осталось
    float danger = 0.0f;                   // 0..1
    std::vector<Protection> saved_by;
    CanRespond can_respond = CanRespond::No;
};

}  // namespace callsign
