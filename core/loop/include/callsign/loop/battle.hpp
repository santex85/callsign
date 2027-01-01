#pragma once

#include <cstdint>
#include <memory>
#include <span>
#include <vector>

#include "callsign/contracts/parts.hpp"
#include "callsign/loop/workers.hpp"

namespace callsign {

// Все числа здесь временные, пока их не уточнит замер на настоящих частях.
// Двадцать шагов в секунду взяты из плана.
struct LoopSettings {
    int ticks_per_second = 20;
    unsigned threads = 1;  // 0: сколько есть у процессора

    // Как часто боец принимает решение, в шагах.
    int think_under_fire_ticks = 4;  // 5 раз в секунду
    int think_contact_ticks = 7;     // около 3 раз в секунду
    int think_quiet_ticks = 20;      // раз в секунду
    float under_fire_s = 5.0f;       // сколько после пули рядом боец считается под огнём

    float cover_search_m = 30.0f;
    std::uint32_t cover_count = 8;
    float nearby_cell_m = 10.0f;

    // Больше путей за один шаг не ищем, остальные бойцы ждут следующих шагов. Поиск занимает около миллисекунды
    // одного потока, так что и тысяча одновременных приказов не задерживает бой.
    std::uint32_t path_searches_per_tick = 64;
};

struct LoopStats {
    std::uint64_t decisions = 0;
    std::uint64_t sharp_reactions = 0;  // решения вне очереди из-за резкой опасности
};

// Один бой. Каждый шаг состоит из трёх частей:
// 1. Думают все сразу, в нескольких потоках, глядя на неизменный мир прошлого шага.
//    Каждый пишет только в свою ячейку.
// 2. Решения принимаются в одном потоке, затем все действуют, снова в нескольких: тело каждого зависит только от него самого.
// 3. Изменения применяются в одном потоке по порядку номеров.
// Поэтому результат не зависит от числа потоков.
//
// События шага доходят до бойцов на следующем шаге, через 50 мс.
class Battle {
public:
    Battle(BattleSetup setup, Parts parts, const Catalog& catalog, LoopSettings settings);

    void step();
    void run_seconds(double seconds);
    // Закрывает журнал. После этого шагать нельзя.
    void finish();

    const Clock& clock() const { return clock_; }
    std::span<const Body> bodies() const { return bodies_; }
    std::span<const Mind> minds() const { return minds_; }
    std::span<const Event> events() const { return events_; }
    std::span<const DecisionRecord> decisions() const { return decisions_; }
    const Projectiles& projectiles() const { return projectiles_; }
    const LoopStats& stats() const { return stats_; }
    unsigned threads() const { return workers_.threads(); }

    // Отпечаток всего состояния боя, включая события и решения последнего шага.
    std::uint64_t digest() const;

private:
    struct Schedule {
        Tick next_think = 0;
        Tick under_fire_until = -1;
        Tick ended_at = 0;  // шаг, на котором кончилось последнее дело
        Tick shot_at = -1;  // шаг последней своей пули, -1: не стрелял
    };
    // Что дошло до бойца с прошлого шага.
    struct Inbox {
        std::vector<EventBody> own_events;
        std::vector<Sound> sounds;
    };
    struct Thought {
        Knowledge knowledge;
        FighterState state;
        std::optional<Decision> decision;
        Schedule schedule;
        bool sharp = false;
    };

    // Кто на этом шаге действует.
    struct Move {
        bool acts = false;
        bool may_find_path = true;
        std::vector<Neighbour> neighbours;
        std::optional<ActionProgress> interrupted;
        ActionResult result;
    };

    void deliver_events();
    Thought think(std::size_t index) const;
    void accept_thoughts();
    void find_neighbours(std::size_t index);
    ActionInput action_input(std::size_t index) const;
    void share_path_searches();
    void apply();
    bool just_finished(const Mind& mind, const Schedule& schedule) const;
    int think_period(const Schedule& schedule, const Knowledge& knowledge) const;
    WorldView world() const;
    void record();

    BattleSetup setup_;
    Parts parts_;
    BodyShapes body_shapes_;
    std::vector<FlareType> flare_types_;
    LoopSettings settings_;
    Workers workers_;
    Clock clock_;

    std::vector<Body> bodies_;
    std::vector<Mind> minds_;
    std::vector<Schedule> schedules_;
    Projectiles projectiles_;
    std::vector<Event> events_;
    std::vector<DecisionRecord> decisions_;
    std::size_t next_scripted_ = 0;
    std::size_t next_flare_ = 0;
    std::vector<Flare> flares_;  // в отпечаток не входят: их задают сценарий и время
    std::vector<FighterId> shooters_;  // стреляли на последнем шаге, в отпечаток не входят: есть Body::fired

    SpatialIndex nearby_;
    std::vector<Inbox> inboxes_;
    std::vector<Thought> thoughts_;
    std::vector<Move> moves_;
    LoopStats stats_;
    bool finished_ = false;
};

}  // namespace callsign
