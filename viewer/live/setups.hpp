#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

#include "callsign/contracts/parts.hpp"

namespace callsign::live {

enum class Place : std::uint8_t {
    Prototype,  // карта прототипа, наши в окопах: до 8 на 12
    Copies,     // карта прототипа, повторённая рядами, стороны равны
    Open,       // ровное поле, стороны равны
};

inline constexpr std::uint32_t most_ours = 8;
inline constexpr std::uint32_t most_theirs = 12;
inline constexpr std::uint32_t most_per_side = 500;

struct Wish {
    Place place = Place::Prototype;
    std::uint32_t ours = most_ours;
    std::uint32_t theirs = most_theirs;  // на повторённой карте и в поле не смотрится: сторон поровну
    bool night = false;                  // только для повторённой карты и поля
    std::uint64_t seed = 1;              // одинаковый номер и выбор дают тот же бой
};

// Неподходящее число бойцов: std::invalid_argument.
// veterans: кто уцелел в прошлом бою. Своих, кого среди них нет, больше нет, на место выбывшего противника приходит новый. Пусто: первый бой.
BattleSetup make_setup(const Wish& wish, const Catalog& catalog, const std::filesystem::path& data_dir, const std::vector<FighterSpec>& veterans = {});


std::string title_of(const Wish& wish);
std::string file_name_of(const Wish& wish);  // у разных боёв разные имена

}  // namespace callsign::live
