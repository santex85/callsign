#pragma once

#include <memory>

#include "callsign/contracts/parts.hpp"

namespace callsign {

// Состояние и характер: подавление, страх, усталость, стресс, раны.
//
// numbers: data/state/state.toml. Из каталога нужны вид оружия и числа suppression_half_m,
// suppression_strong_m из data/state/weapons.toml. Не хватает числа или оно не имеет смысла:
// std::out_of_range или std::invalid_argument сразу, а не посреди боя.
//
// Как величины читать соседям:
// - suppression спадает за секунды, fear за минуты. Сколько боец пролежит, видно по suppression.
// - fear_stage меняется с запасом: вернуться на ступень назад труднее, чем на неё попасть.
// - Занят делом тот, чьё действие выполняется, кроме ожидания и смены позы. Дело снижает страх.
// - Threat::danger здесь умножается на confidence: в danger уверенность закладывать не надо.
// - Раненый, который выбыл (Condition::Incapacitated), сам не встаёт и теряет кровь дальше.
//
// Не меняются в бою: доверие к командиру и обстрелянность. Сведений, верен ли был приказ и что стало
// с соседом, сюда пока не приходит. Оба числа только влияют на страх и на то, сколько боец прижат.
std::unique_ptr<StatePart> make_state(const Catalog& catalog, const ParameterTable& numbers);

}  // namespace callsign
