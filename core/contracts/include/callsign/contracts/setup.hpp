#pragma once

#include <cstdint>
#include <optional>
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
    // Куда отойти, если не выйдет. Задано: командир ведёт бой по плану от подхода до отхода. Пусто: только ведёт к цели рывками.
    std::optional<Vec3> rally = {};
    std::optional<Vec3> attack_from = {};  // группе огня: откуда пойдут свои, их полосу до цели она не простреливает
    std::optional<Vec3> helpers_at = {};   // где своя группа огня, командир знает до боя и врага там не ищет
    std::vector<Vec3> approaches = {};    // обороне: откуда может прийти враг, местность изучили до боя
    std::optional<FighterId> medic = {};  // кого посылать к раненому первым
    bool radio = false;  // по рации на позицию: приказы и доклады слышат все, как бы далеко ни разошлись
    std::vector<std::vector<Vec3>> ways = {};  // атаке: известные подходы, каждый от начала до места, где врываться
    std::vector<Vec3> enemy_places = {};  // где враг закрепился, показали командиру до боя. Кто там и сколько, неизвестно
    std::vector<Vec3> trench = {};  // обороне: свой окоп от края до края, по изломам
    std::vector<float> firepower = {};  // сколько каждый бьёт без перезарядки, по порядку members. Пусто: все одинаковы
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
