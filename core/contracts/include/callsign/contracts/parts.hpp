#pragma once

#include <filesystem>
#include <memory>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

#include "callsign/contracts/action.hpp"
#include "callsign/contracts/ballistics.hpp"
#include "callsign/contracts/catalog.hpp"
#include "callsign/contracts/clock.hpp"
#include "callsign/contracts/knowledge.hpp"
#include "callsign/contracts/random.hpp"
#include "callsign/contracts/setup.hpp"
#include "callsign/contracts/spatial_index.hpp"

// Границы частей ядра.
//
// 1. Части не знают друг о друге, только об этих интерфейсах. Соединяет их core/app.
// 2. Неизменное за бой (земля, числа из data/) часть получает при создании.
//    Меняющееся приходит в Input при каждом вызове.
// 3. Методы const, и цикл зовёт их из нескольких потоков сразу. Между вызовами часть ничего
//    не запоминает: память бойца лежит в общих типах. Исключение одно, Journal.
// 4. Мир меняет только цикл. Часть возвращает результат, цикл его применяет.
// 5. Настоящее положение чужих видят только Perception и Ballistics.
// 6. Ссылки и span из Input живут до конца вызова.

namespace callsign {

// --- Земля ---

// Чем закрыта точка.
enum class Blocker : std::uint8_t { None, Ground, Obstacle };

struct VisibilityQuery {
    Vec3 from;
    Vec3 to;
};

struct VisibilityAnswer {
    bool visible = true;
    Blocker blocker = Blocker::None;  // первое, что закрывает, если смотреть из from
    Material material = Material::Soil;
    Vec3 blocked_at;
};

class Terrain {
public:
    virtual ~Terrain() = default;
    virtual bool contains(Vec2 point) const = 0;
    virtual float height_at(Vec2 point) const = 0;
    virtual VisibilityAnswer visibility(const VisibilityQuery& query) const = 0;
    // Есть ли над точкой перекрытие.
    virtual bool has_overhead_cover(Vec3 point) const = 0;
};

// --- Данные ---

class DataError : public std::runtime_error {
public:
    DataError(std::filesystem::path file, int line, const std::string& message)
        : std::runtime_error(file.string() + ":" + std::to_string(line) + ": " + message),
          file_(std::move(file)),
          line_(line) {}
    const std::filesystem::path& file() const { return file_; }
    int line() const { return line_; }

private:
    std::filesystem::path file_;
    int line_;
};

// Любая ошибка в файле это DataError.
class DataLoader {
public:
    virtual ~DataLoader() = default;
    virtual ParameterTable load_parameters(const std::filesystem::path& file) const = 0;
    virtual Catalog load_catalog(const std::filesystem::path& folder) const = 0;
    virtual std::vector<FighterSpec> load_fighters(const std::filesystem::path& file) const = 0;
    virtual MapDesc load_map(const std::filesystem::path& file) const = 0;
};

// --- Зрение и слух ---

struct WorldView {
    std::span<const Body> bodies;
    const SpatialIndex& nearby;
    Environment environment;
};

struct PerceptionInput {
    Clock clock;
    Random random;
    WorldView world;
    const Body& self;
    const Character& character;
    const FighterState& state;
    std::span<const EventBody> own_events;  // что случилось с самим бойцом
    std::span<const Sound> sounds;          // только те, до которых бойцу достаёт слух
};

class Perception {
public:
    virtual ~Perception() = default;
    virtual std::vector<Percept> observe(const PerceptionInput& input) const = 0;
};

// --- Память и оценка угрозы ---

struct KnowledgeInput {
    Clock clock;
    Random random;
    const Pose& self;
    const Character& character;
    const FighterState& state;
    const Knowledge& previous;
    std::span<const Percept> percepts;
};

struct KnowledgeResult {
    Knowledge knowledge;
    bool sharp_danger = false;  // думать сразу, например услышал подлёт мины
};

class KnowledgePart {
public:
    virtual ~KnowledgePart() = default;
    virtual KnowledgeResult update(const KnowledgeInput& input) const = 0;
};

// --- Состояние и характер ---

struct StateInput {
    Clock clock;
    Random random;
    const Character& character;
    const FighterState& previous;
    const Knowledge& knowledge;
    const ActionProgress& activity;  // дело снижает страх
    std::span<const EventBody> own_events;
};

class StatePart {
public:
    virtual ~StatePart() = default;
    virtual FighterState update(const StateInput& input) const = 0;
};

// --- Путь и укрытия ---

struct PathQuery {
    Vec3 from;
    Vec3 to;
};

struct CoverQuery {
    Vec3 from;
    std::span<const Threat> threats;
    float max_distance_m = 0.0f;
    std::uint32_t max_count = 0;
};

struct CoverSpot {
    Vec3 position;
    Stance stance = Stance::Prone;  // в какой позе здесь укрыт
    std::vector<Protection> gives;
    float path_length_m = 0.0f;
    bool can_return_fire = false;
};

class Navigation {
public:
    virtual ~Navigation() = default;
    // Точки пути без начальной. Пусто (nullopt): пройти нельзя.
    virtual std::optional<std::vector<Vec3>> find_path(const PathQuery& query) const = 0;
    // Ближние места, где можно спрятаться. Пустой список: укрытия нет.
    virtual std::vector<CoverSpot> find_cover(const CoverQuery& query) const = 0;
};

// --- Решение ---

// Только то, что знает сам боец. Мира здесь нет намеренно.
struct DecisionInput {
    Clock clock;
    Random random;
    const Body& self;
    const Character& character;
    const FighterState& state;
    const Knowledge& knowledge;
    const Order& order;
    const ActionProgress& activity;
    std::span<const CoverSpot> covers;
};

class DecisionPart {
public:
    virtual ~DecisionPart() = default;
    virtual Decision decide(const DecisionInput& input) const = 0;
};

// --- Действия ---

struct ActionInput {
    Clock clock;
    Random random;
    const Body& self;
    const Character& character;
    const FighterState& state;
    const ActionProgress& progress;
};

struct ActionResult {
    Pose pose;
    Loadout loadout;
    ActionProgress progress;
    std::vector<Launch> launches;
    std::vector<EventBody> events;  // шаги, перезарядка, перевязка
};

class Actions {
public:
    virtual ~Actions() = default;
    virtual ActionResult advance(const ActionInput& input) const = 0;
};

// --- Пули, мины и гранаты ---

struct BallisticsInput {
    Clock clock;
    RandomSource random;  // поток брать по номеру снаряда: stream(RandomUse::Ballistics, id)
    WorldView world;
    const Projectiles& previous;
    std::span<const Launch> launches;
};

struct BallisticsResult {
    Projectiles projectiles;
    std::vector<Event> events;
};

class Ballistics {
public:
    virtual ~Ballistics() = default;
    virtual BallisticsResult advance(const BallisticsInput& input) const = 0;
};

// --- Журнал ---

struct DecisionRecord {
    FighterId fighter;
    Decision decision;
};

// Голова бойца.
struct Mind {
    Character character;
    FighterState state;
    Knowledge knowledge;
    Order order;
    ActionProgress activity;
};

// Мир после шага clock.tick и всё, что за этот шаг произошло.
struct Frame {
    Clock clock;
    std::span<const Body> bodies;
    std::span<const Mind> minds;
    std::span<const Projectile> projectiles;
    std::span<const Event> events;
    std::span<const DecisionRecord> decisions;
};

// Вызывается из одного потока по порядку: begin, record на каждый шаг, finish.
class Journal {
public:
    virtual ~Journal() = default;
    virtual void begin(const BattleSetup& setup, const Catalog& catalog) = 0;
    virtual void record(const Frame& frame) = 0;
    virtual void finish() = 0;
};

// То же самое, прочитанное из файла. Просмотрщик видит бой только так.
struct RecordedFrame {
    Clock clock;
    std::vector<Body> bodies;
    std::vector<Mind> minds;
    std::vector<Projectile> projectiles;
    std::vector<Event> events;
    std::vector<DecisionRecord> decisions;
};

class RecordReader {
public:
    virtual ~RecordReader() = default;
    virtual const BattleSetup& setup() const = 0;
    virtual const Catalog& catalog() const = 0;
    virtual bool next(RecordedFrame& frame) = 0;  // false: запись кончилась
};

// --- Все части боя вместе ---

// Земля стоит первой и уничтожается последней: другие части могут на неё ссылаться.
struct Parts {
    std::unique_ptr<Terrain> terrain;
    std::unique_ptr<Navigation> navigation;
    std::unique_ptr<Perception> perception;
    std::unique_ptr<KnowledgePart> knowledge;
    std::unique_ptr<StatePart> state;
    std::unique_ptr<DecisionPart> decision;
    std::unique_ptr<Actions> actions;
    std::unique_ptr<Ballistics> ballistics;
    std::unique_ptr<Journal> journal;
};

}  // namespace callsign
