#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>

#include "callsign/contracts/parts.hpp"

namespace callsign {

// Из чего части создаются. Каталог и карта нужны только на время вызова.
struct AssemblyInput {
    const MapDesc& map;
    const Catalog& catalog;
    std::filesystem::path data_dir;     // папка data/, числа части X лежат в data_dir / "X"
    std::filesystem::path record_file;  // куда писать бой, пусто: не писать
};

// Загрузчик файлов из data/.
std::unique_ptr<DataLoader> make_data_loader();

// Собирает ядро. Здесь решается, какая часть настоящая, а какая пока заглушка.
Parts assemble_parts(const AssemblyInput& input);

// К началу боя каждый знает своё отделение и где оно стоит. Отделение это squad_size бойцов одной стороны подряд по списку,
// восемь это временное число.
// Про остальных своих не знает ничего: их места он увидит или услышит сам.
// Вызывать, когда все уже расставлены. Кого боец знал и раньше, остаётся как было.
void introduce_squads(BattleSetup& setup, std::size_t squad_size = 8);

// Даёт командира каждому такому же отделению. Задача отделения это приказ того, кто стоит в середине списка.
// Старше тот, кто опытнее, а при равном опыте кто больше верит командиру: сам командир верит себе полностью. Правило временное.
// Без этого вызова отделений в бою нет, каждый действует сам по своему приказу.
void form_squads(BattleSetup& setup, std::size_t squad_size = 8);

// Пустой бой: ровная карта 100x100 м, бойцы стоят двумя группами у противоположных краёв. Своё отделение каждый знает.
BattleSetup make_empty_battle(std::uint32_t ours, std::uint32_t theirs, std::uint64_t seed);

}  // namespace callsign
