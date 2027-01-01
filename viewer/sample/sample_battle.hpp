#pragma once

#include <filesystem>
#include <memory>
#include <string_view>

#include "callsign/contracts/parts.hpp"

// Учебный бой для просмотрщика на карте прототипа, две минуты.
// Кто когда что решает, почему и кого ранит, заранее расписано в sample_battle.cpp. Это не ум бойцов
// и не бой игры: настоящие здесь только карта, цикл, видимость и запись.
namespace callsign::sample {

inline constexpr std::string_view note =
    "Учебная запись: кто что решает и кого ранит, расписано заранее. Бойцы здесь ничего не решают сами.";

inline constexpr double battle_seconds = 120.0;

// Играет бой и отдаёт его журналу.
void play_sample_battle(const std::filesystem::path& data_dir, std::unique_ptr<Journal> journal);

}  // namespace callsign::sample
