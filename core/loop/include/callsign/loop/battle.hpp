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
    int command_ticks = 20;          // раз в секунду командир решает за отделение (10–40)
    float fuse_pop_audible_m = 20.0f;  // дальность, на которой слышен хлопок запала: временное, в источниках не нашли
    float under_fire_s = 5.0f;       // сколько после пули рядом боец считается под огнём

    float cover_search_m = 30.0f;
    std::uint32_t cover_count = 8;

    // Поиск укрытий дорогой, поэтому боец опирается на прежний список, а поиски разнесены по шагам.
    // Все числа временные, в скобках разумный диапазон.
    int cover_keep_ticks = 15;             // столько прежний список годится без оговорок (5–20)
    int cover_max_age_ticks = 20;          // старше: искать срочно, это одна секунда (10–40)
    float cover_moved_m = 0.3f;            // сдвинулся дальше: список пора обновить (0,1–0,5). Не больше следующего числа:
                                           // иначе, переступив в окопе, боец решил бы, что из укрытия вышел
    float cover_same_place_m = 0.3f;       // ближе этого к месту боец уже на нём (0,1–0,5)
    std::uint32_t cover_searches_per_tick = 40;  // столько поисков за шаг, пока никто не ждёт слишком долго (20–80)
    int cover_wait_ticks = 6;              // дольше этого боец под резкой опасностью поиска не ждёт (2–10)
    float cover_near_m = 10.0f;            // закрытое от всех угроз дальше: искать и ближнее, закрытое от точных (5–15)
    float cover_exact_rad = 0.35f;         // точная угроза: ошибка стороны не больше этой (0,2–0,5)
    float nearby_cell_m = 10.0f;

    // Больше путей за один шаг не ищем, остальные бойцы ждут следующих шагов. Поиск занимает около миллисекунды
    // одного потока, так что и тысяча одновременных приказов не задерживает бой.
    std::uint32_t path_searches_per_tick = 64;
};

struct LoopStats {
    std::uint64_t decisions = 0;
    std::uint64_t sharp_reactions = 0;  // решения вне очереди из-за резкой опасности
    std::uint64_t cover_searches = 0;
    std::uint64_t cover_reused = 0;     // решения по прежнему списку укрытий
    std::uint64_t cover_delayed = 0;    // срочные поиски, которым не хватило места в шаге, когда они понадобились
    std::uint32_t most_cover_searches = 0;  // за один шаг
    Tick longest_cover_wait = 0;        // сколько шагов ждал самый долгий срочный поиск
};

// Один бой. Каждый шаг состоит из трёх частей:
// 1. Думают все сразу, в нескольких потоках, глядя на неизменный мир прошлого шага.
//    Каждый пишет только в свою ячейку. Между «заметил» и «решил» один поток раздаёт поиски укрытий.
// 2. Решения принимаются в одном потоке, затем все действуют, снова в нескольких: тело каждого зависит только от него самого.
// 3. Изменения применяются в одном потоке по порядку номеров.
// Поэтому результат не зависит от числа потоков.
//
// События шага доходят до бойцов на следующем шаге, через 50 мс.
//
// Укрытия. Найденный список боец помнит и решает по нему до секунды, если почти не сдвинулся.
// При резкой опасности и при новой угрозе ищет сразу. Если срочных поисков больше, чем помещается в шаг, первыми ищут те, кому опаснее.
// Остальные решают тут же по прежнему списку, а когда дойдёт очередь, ищут и решают ещё раз, не позже cover_wait_ticks.
class Battle {
public:
    Battle(BattleSetup setup, Parts parts, const Catalog& catalog, LoopSettings settings);

    void step();
    void run_seconds(double seconds);
    // Игрок велит бойцу отделения. Командир узнаёт об этом на следующем шаге. Те же слова на тех же шагах дают тот же бой.
    // Такого приказа нет или бойцом никто не командует: std::invalid_argument.
    void ask(const PlayerAsked& wish);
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
    // Куда целился с этого места, а пулю что-то заслонило. Сменил место: забыл, оттуда может быть видно.
    struct BlockedShots {
        Vec3 from;
        std::vector<Vec3> targets;
    };
    // Что дошло до бойца с прошлого шага.
    struct Inbox {
        std::vector<EventBody> own_events;
        std::vector<Sound> sounds;
    };
    // Услышал приказ, но ещё не взялся: пока действует прежний.
    struct HeardOrder {
        Order order;
        Tick due = 0;
    };
    // Что боец помнит об укрытиях вокруг. Место хранения здесь, а не в Mind: это не знание бойца о мире,
    // а способ не искать заново то же самое.
    struct CoverMemory {
        std::vector<CoverSpot> spots;
        std::vector<Threat> threats;  // от чего искал: на них указывают номера saves_from
        Vec3 from;                // откуда искал
        Tick searched_at = -1;    // -1: списка нет
        Tick urgent_since = -1;   // ждёт срочного поиска с этого шага, -1: не ждёт
        bool under_fire = false;  // ждёт, потому что пуля прошла рядом или попала
    };
    enum class CoverNeed : std::uint8_t { None, Fresher, Urgent };
    struct Thought {
        Knowledge knowledge;
        FighterState state;
        Character character;  // какой он сейчас, со всем пережитым
        std::vector<LivedThrough> moments;
        std::optional<Decision> decision;
        Schedule schedule;
        bool sharp = false;
        bool decides = false;
        CoverNeed need = CoverNeed::None;
        bool under_fire = false;  // пуля рядом или попадание на этом шаге, а если ждёт поиска, то и раньше
        bool search = false;
        bool search_near = false;  // хватило ли места в шаге и на второй, ближний поиск
        std::vector<CoverSpot> found;
        std::optional<CommandResult> command;  // пусто: командовать не спрашивали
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
    bool hears(FighterId listener, Vec3 from, float radius_m) const;
    void hear_order(const OrderGiven& given, FighterId from);
    std::vector<const SquadPlan*> friends_of(std::size_t index) const;
    void take_orders();
    std::vector<StandingAsk> asked_of(std::size_t squad) const;
    void take_words(std::size_t index);
    void notice_turns(std::size_t index, const SquadPlan& next);
    void notice_fallen(std::size_t index, Thought& thought) const;
    Signal signal_for(std::size_t index) const;
    std::optional<CommandResult> command(std::size_t index, const Thought& thought) const;
    Thought notice(std::size_t index) const;
    CoverNeed cover_need(const CoverMemory& memory, const Thought& thought, Vec3 position) const;
    void share_cover_searches();
    std::vector<CoverSpot> find_covers(const Pose& pose, const Knowledge& knowledge, bool near) const;
    void decide(std::size_t index);
    std::vector<CoverSpot> remembered_covers(const CoverMemory& memory, Vec3 position, std::span<const Threat> threats) const;
    void accept_thoughts();
    void find_neighbours(std::size_t index);
    ActionInput action_input(std::size_t index) const;
    void share_path_searches();
    void apply();
    bool just_finished(const Mind& mind, const Schedule& schedule) const;
    int think_period(const Schedule& schedule, const Knowledge& knowledge) const;
    WorldView world() const;
    void record();
    void trip_wires(std::size_t index, Vec3 before, std::vector<Launch>& launches);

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
    std::vector<std::optional<std::size_t>> squad_of_;  // номер отделения каждого бойца
    std::vector<SquadPlan> plans_;  // план каждого бойца, если командует он
    std::vector<Tick> voice_at_;    // когда каждый в последний раз слышал своего командира
    std::vector<std::optional<HeardOrder>> heard_;
    std::vector<char> took_order_;  // взялся за приказ на этом шаге
    std::vector<StandingAsk> standing_;  // что игрок велел каждому. Пусто: ничего и никому
    std::vector<PlayerAsked> asked_;     // велел с прошлого шага
    std::vector<CoverMemory> cover_memory_;
    std::vector<BlockedShots> blocked_shots_;
    Projectiles projectiles_;
    std::vector<Event> events_;
    std::vector<DecisionRecord> decisions_;
    std::size_t next_scripted_ = 0;
    std::size_t next_flare_ = 0;
    std::vector<Flare> flares_;  // в отпечаток не входят: их задают сценарий и время
    std::vector<Tripwire> armed_;      // растяжки, которые ещё не сработали, и какая на них граната
    WeaponId charge_;
    std::vector<FighterId> shooters_;  // стреляли на последнем шаге, в отпечаток не входят: есть Body::fired

    SpatialIndex nearby_;
    std::vector<Inbox> inboxes_;
    std::vector<Thought> thoughts_;
    std::vector<std::size_t> deciding_;  // кто решает на этом шаге, сначала те, кто ищет укрытие
    std::vector<Move> moves_;
    LoopStats stats_;
    bool finished_ = false;
};

}  // namespace callsign
