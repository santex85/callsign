#pragma once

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

// Пустой бой: ровная карта 100x100 м, бойцы стоят двумя группами у противоположных краёв.
BattleSetup make_empty_battle(std::uint32_t ours, std::uint32_t theirs, std::uint64_t seed);

}  // namespace callsign
