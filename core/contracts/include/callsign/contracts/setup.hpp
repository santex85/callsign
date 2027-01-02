#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "callsign/contracts/ballistics.hpp"
#include "callsign/contracts/fighter.hpp"
#include "callsign/contracts/flare.hpp"
#include "callsign/contracts/knowledge.hpp"
#include "callsign/contracts/map.hpp"

namespace callsign {

struct FighterSpec {
    std::string name;
    Side side = Side::Ours;
    Pose pose;
    Loadout loadout;
    Character character;
    FighterState state;
    Order order;
    Knowledge knowledge;  // что боец уже знает к началу боя
    // Кто это и кто его друг, именами из fighters.toml. Сам name в бою может быть другим.
    // Кто из бойцов боя этот друг, лежит в Character::buddy: его находит introduce_squads.
    std::string person = {};
    std::string friend_name = {};
};

struct Environment {
    float light = 1.0f;  // 0 полная темнота, 1 ясный день. Это фон на весь бой, осветительные мины отдельно
    float haze_visibility_m = 0.0f;  // дальше этого в дымке не видно человека. 0: дымки нет. Вспышки и мины решает зрение
};

// Огонь по сценарию: миномёт из-за края карты или пуля неизвестно откуда.
struct ScriptedLaunch {
    Tick tick = 0;
    Launch launch;
};

// Отделение. У него есть задача, а кому что делать, решает его командир.
struct SquadSpec {
    std::vector<FighterId> members;  // по старшинству, первый командует
    Order task;
};

// Всё, с чего начинается бой. Число бойцов это длина списка fighters.
struct BattleSetup {
    std::uint64_t seed = 0;
    MapDesc map;
    Environment environment;
    std::vector<FighterSpec> fighters;
    std::vector<ScriptedLaunch> scripted_launches;
    std::vector<ScriptedFlare> scripted_flares;
    std::vector<SquadSpec> squads;  // боец состоит не больше чем в одном. Кто ни в одном, действует сам
};

}  // namespace callsign
