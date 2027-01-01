#pragma once

#include <memory>

#include "callsign/contracts/parts.hpp"

namespace callsign {

// Решение бойца: собрать возможные поступки, взвесить доводы за и против, выбрать лучший.
// Правила одни для всех и для обеих сторон. Разница только в чертах, знаниях и состоянии.
//
// numbers: data/decision/numbers.toml. Из каталога нужны magazine_rounds и effective_range_m у стрелкового
// оружия, throw_distance_m, fragment_range_m и fuze_delay_s у гранат. Не хватает числа или оно не имеет смысла:
// std::out_of_range или std::invalid_argument сразу, а не посреди боя.
//
// Что в ответе:
// - score это сумма весов всех доводов. Случайный порыв входит в довод State.
// - reason.text говорит, чем выбранное лучше второго по счёту варианта. Кто прячется, сравнивает с тем, чтобы подняться.
// - rejected: лучшие из отвергнутых, по убыванию score, не больше rejected_max. Их reason.text говорит,
//   чем вариант хуже выбранного. Пуст не бывает.
// - при keep_current причина тоже есть, а action повторяет начатое.
//
// О чём договорились с частью «действия»:
// - target у Peek, Shoot и ThrowGrenade это точка на земле, где, по мнению бойца, враг. Высоту прицела и то,
//   как подняться, выбирают действия.
// - target_stance у Shoot это поза врага, какой боец её запомнил. Пусто: не знает.
// - Своего на линии огня и у места броска гранаты проверяет решение, по тому, где боец своих помнит.
// - Shoot это одна очередь. Паузы между очередями выбирает решение. После неё боец остаётся высунувшимся.
// - MoveTo: stance это способ. Standing бег в рост, Crouching шаг пригнувшись, Prone ползком. Рывок под огнём
//   не длиннее dash_s обеспечивает решение: по elapsed_s бойца пора уложить.
// - ChangeStance и Wait опускают за укрытие. Wait не кончается сам: по elapsed_s боец помнит, сколько уже лежит.
// - Wait или ChangeStance с target, отличным от нуля: бросил гранату в эту точку и ждёт взрыва.
std::unique_ptr<DecisionPart> make_decision(const Catalog& catalog, const ParameterTable& numbers);

}  // namespace callsign
