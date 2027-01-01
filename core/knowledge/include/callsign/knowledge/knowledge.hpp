#pragma once

#include <memory>

#include "callsign/contracts/parts.hpp"

namespace callsign {

// Настоящие память и оценка угрозы. Общие числа лежат в data/knowledge/knowledge.toml, числа каждой угрозы
// в data/knowledge/threats.toml. Нет числа это std::out_of_range, плохое число std::invalid_argument.
//
// Память. Мира здесь нет: всё, что боец помнит, пришло из ощущений и может быть неверным.
//   Пока боец человека не замечает, уверенность падает, а ошибка места растёт. Меняются они не каждый шаг,
//   а раз в review_s. Ничего не случилось и боец стоит: память за шаг не меняется ни на бит.
//   Повторы одного звука ответ не уточняют. Место меняется, только если новое точнее или спорит со старым.
//   Звук или пулю боец приписывает тому, о ком помнит в той стороне, и может приписать не тому.
// Угроза. Какой признак говорит об угрозе, решают данные: у строки каталога есть число danger_<признак>.
//   Признаки: person, shot, bullet, crack, incoming, explosion, fragment, flare.
//   Угроза от человека имеет source и повторяет место из памяти. У остальных есть только направление.
std::unique_ptr<KnowledgePart> make_knowledge(const Catalog& catalog, const ParameterTable& numbers);

}  // namespace callsign
