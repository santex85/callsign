#pragma once

#include <cstddef>
#include <vector>

namespace callsign {

// Просьба о дорогой работе, на которую в одном шаге всем места не хватит: поиск укрытия или пути.
struct Turn {
    std::size_t index = 0;  // чья
    int rank = 0;           // меньше: раньше
    float weight = 0.0f;    // при равном rank больше: раньше
    float waited = 0.0f;    // потом кто дольше ждёт, в любых единицах, общих для всех
    float lot = 0.0f;       // потом меньше: раньше. Жребий или черёд сторон, но не номер:
                            // бойцы одной стороны стоят подряд, и она всегда была бы первой
    bool must = false;      // ждать больше нельзя: пройдёт и сверх room
};

// Кому досталось место, по порядку очереди. Предел это число, а не время: иначе бой зависел бы от скорости компьютера.
std::vector<std::size_t> take_turns(std::vector<Turn> turns, std::size_t room);

}  // namespace callsign
