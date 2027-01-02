#pragma once

#include <cstddef>
#include <filesystem>
#include <memory>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

#include "callsign/contracts/action.hpp"
#include "callsign/contracts/ballistics.hpp"
#include "callsign/contracts/body_shape.hpp"
#include "callsign/contracts/catalog.hpp"
#include "callsign/contracts/clock.hpp"
#include "callsign/contracts/flare.hpp"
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

// Листва закрывает взгляд, но не останавливает пулю.
enum class RayKind : std::uint8_t { Sight, Bullet };

struct VisibilityQuery {
    Vec3 from;
    Vec3 to;
    RayKind ray = RayKind::Sight;
};

struct VisibilityAnswer {
    bool visible = true;  // для пули: долетит
    Blocker blocker = Blocker::None;  // первое, что останавливает именно этот луч, если идти из from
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
    // В файле оружие названо по имени, в Loadout попадает номер строки каталога.
    virtual std::vector<FighterSpec> load_fighters(const std::filesystem::path& file, const Catalog& catalog) const = 0;
    virtual MapDesc load_map(const std::filesystem::path& file) const = 0;
};

// --- Зрение и слух ---

struct WorldView {
    std::span<const Body> bodies;
    const SpatialIndex& nearby;
    Environment environment;
    std::span<const Flare> flares = {};  // горят сейчас
    // У кого Body::fired, по порядку номеров: вспышку видно далеко, и искать стрелявших среди всех было бы долго.
    std::span<const FighterId> shooters = {};
    std::span<const Tripwire> tripwires = {};  // ещё не сработали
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
    // Что этот боец уже знает: за кем он следит взглядом. Это его мнение, а не правда о мире,
    // поэтому увиденным оно само по себе не становится. nullptr: ничего не знает.
    const Knowledge* known = nullptr;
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
    std::optional<Side> side = {};  // за кого сам боец. Цикл передаёт всегда, пусто значит «забыли»: это ошибка, а не «свои»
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
    std::optional<Side> side = {};  // за кого сам боец, правило то же, что в KnowledgeInput
};

class StatePart {
public:
    virtual ~StatePart() = default;
    virtual FighterState update(const StateInput& input) const = 0;
    // Какой он сейчас: врождённые черты вместе с тем, что пережил. Всем остальным частям цикл отдаёт эти, а не врождённые.
    virtual Character now(const Character& born, const FighterState& /*state*/) const { return born; }
    // Через сколько секунд он берётся за услышанный приказ.
    virtual float heed_s(const Character& /*now*/, const FighterState& /*state*/) const { return 0.0f; }
    // Каким он выйдет на следующий бой: успел отдохнуть и залечить раны, а пережитое и опыт остались. begun: каким начинал этот.
    virtual FighterState after_battle(const Character& /*born*/, const FighterState& begun, const FighterState& /*ended*/) const { return begun; }
};

// --- Путь и укрытия ---

struct PathQuery {
    Vec3 from;
    Vec3 to;
};

struct CoverQuery {
    Vec3 from;
    Vec3 eye;                                // откуда боец смотрит
    std::span<const FamiliarArea> familiar;  // что он знает и без взгляда
    std::span<const Threat> threats;
    float max_distance_m = 0.0f;
    std::uint32_t max_count = 0;
    bool include_partial = false;  // отдать и места, где заслон закрывает лишь от части угроз. Они идут после полных
};

struct CoverSpot {
    Vec3 position;
    Stance stance = Stance::Prone;  // в какой позе здесь укрыт
    std::vector<Protection> gives;
    float path_length_m = 0.0f;
    bool is_current = false;  // боец уже здесь, путь нулевой
    bool can_return_fire = false;
    std::vector<std::uint32_t> saves_from;  // от каких угроз спасает: номера в CoverQuery::threats по возрастанию
};

class Navigation {
public:
    virtual ~Navigation() = default;
    // Точки пути без начальной. Пусто (nullopt): пройти нельзя.
    virtual std::optional<std::vector<Vec3>> find_path(const PathQuery& query) const = 0;
    // Начало того же пути, быстро и на любое расстояние. Кончается либо самой целью, либо промежуточной точкой,
    // и до неё не меньше 5 м от цели: тогда, подходя к ней, спрашивают снова. Пусто, как и у find_path: пройти нельзя.
    virtual std::optional<std::vector<Vec3>> find_path_start(const PathQuery& query) const { return find_path(query); }
    // Ближние места, где можно спрятаться. Пустой список: боец не знает укрытия.
    // Отдаёт только то, что боец мог знать: место под ним, место внутри familiar
    // или место, которое само либо его край видно из eye. Про остальную местность молчит.
    // Если боец уже укрыт там, где стоит, это место в ответе есть, с is_current.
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
    // Своя у каждого бойца и одинаковая весь бой. Нужна для того, что решилось один раз и держится,
    // random же на каждом шаге новый.
    Random steady{0, 0};
    std::optional<float> since_shot_s = {};  // сколько прошло с последней своей пули. Пусто: в этом бою не стрелял
    std::span<const Vec3> blocked_shots = {};  // куда отсюда уже целился и пулю что-то заслонило
    std::span<const OwnWay> own_at = {};       // где, по словам командира, свои: идут, лежат или сейчас пойдут
};

class DecisionPart {
public:
    virtual ~DecisionPart() = default;
    virtual Decision decide(const DecisionInput& input) const = 0;
};

// --- Отделение ---

enum class SquadPhase : std::uint8_t { Advance, Cover, Bound, Approach, Settled };  // Settled: бой стих, закрепились

// Что командир кому сказал в последний раз.
struct ToldOrder {
    Order order;
    Tick at = -1;  // -1: ещё ничего
    Tick since = -1;  // с какого шага приказ один и тот же
};

// Что боец уже доложил командиру, чтобы не повторяться.
struct Spoken {
    struct Matter {
        Tick noticed = -1;  // когда появилось, о чём сказать. -1: не о чем
        Tick said = -1;     // когда сказал, -1: ещё не сказал
    };
    struct Enemy {
        std::uint32_t contact = 0;  // Contact::id
        Matter matter;
        Vec3 place;  // где назвал в прошлый раз
    };
    std::vector<Enemy> enemies;
    Matter wound;
    std::uint32_t wounds = 0;  // о скольких ранах речь в wound
    Matter ammo;
    std::optional<int> rounds_at_first;  // с чем начал. Пусто: докладывать ещё не спрашивали
    Matter in_place;
    Vec3 place;                     // о каком месте речь в in_place
    std::vector<FighterId> fallen;  // о ком уже сказал
    std::uint32_t wires = 0;        // о скольких растяжках из Knowledge::tripwires уже сказал
};

// План в голове командира. Хранит его цикл, у каждого бойца свой: погиб командир, пропал и план.
// Условный знак другим отделениям своей стороны, ракетой: его видят все командиры.
enum class Signal : std::uint8_t { None, Rush, Leave };  // Rush: врываемся, перенесите огонь; Leave: отходим

// Что командир обороны решил делать. Новые добавлять в конец.
enum class DefenceIdea : std::uint8_t {
    HoldPlaces,  // каждый держит своё место и смотрит за своим подходом
    Meet,        // к окопу подходят: собраться там, где войдут
    Seal,        // ворвались: перекрыть окоп и собрать к этому месту соседей
    ThrowOut,    // их мало, наших рядом хватает: выбить
};

// Последнее, что игрок велел бойцу.
struct StandingAsk {
    PlayerAsked ask;
    Tick at = -1;  // -1: ещё ничего
};

// Как командир понял слова игрока.
struct AskedOrder {
    Tick at = -1;  // о каком StandingAsk речь
    Order order;
    Tick there = -1;    // когда боец дошёл
    bool done = false;  // сделано, дальше им распоряжается командир
};

struct SquadPlan {
    SquadPhase phase = SquadPhase::Advance;
    Tick since = 0;          // с какого шага длится phase
    Tick enemy_known = -1;   // когда в последний раз знал о враге, -1: не знал
    std::uint8_t moving = 0;  // какая половина делает рывок сейчас или сделает следующей
    Vec3 start;               // откуда считать полосы движения
    Vec3 aim;                 // куда велел прикрывать
    Tick aimed_at = 0;        // когда выбрал это место
    std::vector<std::uint8_t> half;  // половина каждого по порядку SquadSpec::members, пусто: не делил
    std::vector<float> lane_m;       // его полоса: насколько правее прямой от start к цели
    std::vector<ToldOrder> told;
    std::vector<Vec3> place;       // место каждого: в обороне его пост, в атаке где собраться перед рывком
    std::vector<Vec3> line;        // откуда атака ведёт огонь до первого рывка: край скрытого места
    Tick attack_since = -1;        // когда кончился скрытый подход
    std::uint8_t lost = 0;         // сколько своих выбыло, по его мнению, и сколько было, когда это началось
    std::uint8_t lost_before = 0;
    Tick lost_at = -1;             // когда выбыл первый из последних подряд
    bool leaving = false;          // решил отходить и уже не передумает
    Signal signal = Signal::None;  // какой знак подал последним
    std::vector<std::uint8_t> sector;  // у кого какой подход под наблюдением, номер
    std::uint8_t sector_lost = 0;      // сколько людей не было, когда делил секторы
    std::vector<std::uint8_t> tried;   // сколько раз подряд он не смог бить, куда велено
    std::vector<FighterId> helped;     // кому из раненых уже помогли
    std::optional<FighterId> patient;  // к кому послан helper
    FighterId helper;
    Tick help_since = -1;
    std::int8_t way = -1;              // каким подходом идёт часть атаки, номер в SquadSpec::ways. -1: ещё не выбрал
    std::vector<Vec3> stops;           // этот подход по перебежкам, последняя в окоп
    std::uint8_t leg = 0;              // какая перебежка следующая
    Tick moved_at = -1;                // когда подход в последний раз продвинулся
    std::vector<std::uint8_t> failed;  // какие подходы уже не удались
    std::vector<Vec3> worked;          // какие места врага уже были под огнём
    std::vector<Tick> worked_at;       // и когда в последний раз
    std::vector<OwnWay> own_at;        // где свои и куда сейчас пойдут: говорит своим и другим отделениям
    std::vector<Vec3> wanted;          // какие места врага мешают идти: просит прижать
    std::vector<OwnWay> keep_clear;    // то же про всех, кого он знает: через эти места не стрелять
    std::vector<Tripwire> wires;       // о каких чужих растяжках знает
    DefenceIdea idea = DefenceIdea::HoldPlaces;  // замысел обороны и с какого шага
    Tick idea_since = 0;
    std::vector<Vec3> home;            // в обороне: чьё место какое, пока всё по-старому
    std::optional<Vec3> breach;        // где враг ворвался в окоп
    Tick breach_at = -1;               // когда там в последний раз кого-то замечали
    Tick pressed_at = -1;              // когда врага в последний раз замечали у нашего окопа или в нём. -1: не подходил или отбит
    std::uint8_t breach_count = 0;     // сколько их там, по его мнению
    std::uint8_t entry = 0;            // у какого подхода встречают, номер в SquadSpec::ways
    std::uint32_t wires_weighed = 0;   // о скольких растяжках знал, когда в последний раз сравнивал подходы
    bool mined = false;                // последний подход бросил из-за растяжек
    std::vector<AskedOrder> asked;     // что велел игрок, по порядку SquadSpec::members. Пусто: ничего
    Why why;        // чем его последний замысел не такой, как у среднего человека
    Spoken spoken;  // у командира пусто
};

// Только то, что знает сам боец, и состав отделения. Мира здесь нет намеренно, как и у решения.
struct CommandInput {
    Clock clock;
    Random random;
    const Body& self;
    const Character& character;
    const FighterState& state;
    const Knowledge& knowledge;
    const SquadSpec& squad;
    const SquadPlan& plan;  // каким он вернул его в прошлый раз
    Tick voice_at = -1;            // когда в последний раз слышал голос того, кто командует его отделением, -1: не слышал
    Signal signal = Signal::None;  // какой знак подало другое отделение его стороны
    std::optional<float> since_shot_s = {};  // сколько прошло с его последней пули. Пусто: не стрелял
    std::vector<const SquadPlan*> friends = {};  // что сказали по рации командиры других отделений его стороны
    const Character* born = nullptr;  // врождённые черты, чтобы назвать причину замысла. Пусто: те же, что character
    std::vector<StandingAsk> asked = {};  // что велел игрок, по порядку SquadSpec::members. Пусто: ничего
};

struct CommandResult {
    SquadPlan plan;
    std::vector<OrderGiven> orders;
    std::vector<ReportGiven> reports = {};  // что доложил командиру, если сам не командует
};

// Цикл раз в секунду спрашивает каждого бойца отделения, который в строю. Командир ли он сейчас, решает эта часть
// по тому, что он знает о старших. Не командир: ни одного приказа, но, может быть, доклад,
// а план тот, что он знает с чужих слов, и его spoken.
class SquadPart {
public:
    virtual ~SquadPart() = default;
    virtual CommandResult command(const CommandInput& input) const = 0;
};

// --- Действия ---

// Человек вплотную к бойцу: его чувствуют плечом, поэтому это положение настоящее, а не то, что боец помнит.
// Стороны здесь нет намеренно: телу всё равно, чьё другое тело.
struct Neighbour {
    FighterId id;
    Pose pose;
    Condition condition = Condition::Active;
};

struct ActionInput {
    Clock clock;
    Random random;
    const Body& self;
    const Character& character;
    const FighterState& state;
    const ActionProgress& progress;
    // Не пусто на первом шаге нового действия, если оно прервало начатое. Убрать последствия
    // прерванного, например Pose::exposed после выглядывания, должна эта часть.
    const ActionProgress* interrupted = nullptr;
    // Можно ли на этом шаге искать путь. Нет: цикл отложил поиск, чтобы шаг не вышел долгим, и скоро разрешит.
    bool may_find_path = true;
    // Все, до кого бойцу меньше neighbour_reach_m, какими они были после прошлого шага.
    std::span<const Neighbour> neighbours = {};
};
// Два лежащих тела и то, что оба пройдут за шаг.
inline constexpr float neighbour_reach_m = 2.5f;

// Нужен ли бойцу поиск пути на этом шаге. Soon: ещё идёт по прежнему куску. Now: без него встанет.
enum class PathNeed : std::uint8_t { None, Soon, Now };

struct ActionResult {
    Pose pose;
    Loadout loadout;
    ActionProgress progress;
    std::vector<Launch> launches;
    std::vector<EventBody> events;  // шаги, перезарядка, перевязка. Выстрел и его звук создаёт баллистика
};

// Цикл зовёт действия всех бойцов сразу из нескольких потоков, поэтому advance и path_need:
// - меняют только то, что возвращают, и ничего не хранят в части, даже счётчика или кэша;
// - видят только своего бойца и соседей из Input, какими те были после прошлого шага: что сделают другие, ещё неизвестно;
// - случайность берут только из Input, она своя у каждого бойца.
// Что касается других (выстрел, звук), отдают в ActionResult: цикл соберёт это по порядку номеров.
class Actions {
public:
    virtual ~Actions() = default;
    virtual ActionResult advance(const ActionInput& input) const = 0;
    // Отвечает быстро, сам путь не ищет.
    virtual PathNeed path_need(const ActionInput&) const { return PathNeed::None; }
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
    std::vector<Event> events;  // ShotFired и звук выстрела на каждый Launch из стрелкового оружия, дальше полёт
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
    // Почему он делает то, что делает. Отвергнутые варианты лежат в кадре шага decided_at.
    Reason reason;
    Tick decided_at = -1;  // -1: ещё ничего не решал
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
// Кадр с номером N это состояние после шага N, кадр 0 это начало боя.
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
    virtual std::size_t frame_count() const = 0;
    virtual RecordedFrame read(std::size_t frame) = 0;  // любой кадр в любом порядке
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
    std::unique_ptr<SquadPart> squad;  // не нужна, если в бою нет отделений
    std::unique_ptr<Actions> actions;
    std::unique_ptr<Ballistics> ballistics;
    std::unique_ptr<Journal> journal;
};

}  // namespace callsign
