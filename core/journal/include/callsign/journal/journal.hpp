#pragma once

#include <filesystem>
#include <memory>
#include <vector>

#include "callsign/contracts/parts.hpp"

namespace callsign {

// Запись боя в файл и чтение обратно.
//
// В файле всё, что журнал получил от цикла: начальная обстановка, каталог и каждый шаг целиком.
//   Дробные числа хранятся бит в бит. Одинаковый бой даёт одинаковый файл.
// Шаги пишутся разницей с прошлым шагом, раз в 100 шагов целиком. Поэтому читать подряд быстро,
//   а прыжок в любое место стоит не больше 100 шагов разбора.
// Каждый шаг сразу уходит в файл: если игра упала, записанное до падения читается.
// Файл читает только та сборка, у которой такие же общие типы. Запись это инструмент разбора,
//   а не сохранённая игра: после изменения типов бой нужно записать заново.

// Пишет в file, старый файл заменяет. Пустой путь: никуда не писать.
// Не удалось записать: std::runtime_error. Шаги не по порядку: std::logic_error.
std::unique_ptr<Journal> make_journal(std::filesystem::path file);

class BattleRecord : public RecordReader {
public:
    // false: у файла нет конца, бой оборвался или хвост испорчен. Кадры до обрыва доступны.
    virtual bool complete() const = 0;
};

// Не запись, другая версия или испорченное начало: std::runtime_error сразу.
// Испорченный кадр: std::runtime_error из read. Номер больше последнего: std::out_of_range.
// Одним читателем пользоваться из одного потока.
std::unique_ptr<BattleRecord> open_record(const std::filesystem::path& file);

// Решение, по которому нельзя понять бойца.
struct UnexplainedDecision {
    Tick tick = 0;
    FighterId fighter;
    bool no_reason = false;    // у поступка или у отвергнутого варианта нет текста причины
    bool no_rejected = false;  // не записано ни одного отвергнутого варианта
};

// Проходит всю запись. Пустой ответ: у каждого решения есть причина и отвергнутые варианты.
std::vector<UnexplainedDecision> unexplained_decisions(RecordReader& record);

}  // namespace callsign
