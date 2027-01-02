#pragma once

#include <cstddef>
#include <cstdint>
#include <iosfwd>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "callsign/journal/journal.hpp"

// Просмотрщик: запись боя превращается в одну страницу без внешних файлов.
//
// collect_film проходит запись один раз по порядку и оставляет то, что показывает страница.
// Дробные числа округлены: место до сантиметра, величины 0..1 до сотых, угол до градуса.
// «Не число» и бесконечность остаются собой, страница так и пишет.
namespace callsign::viewer {

using Row = std::vector<std::int64_t>;  // первое число всегда номер шага

// Величина, которая держится, пока не изменится. Строка добавляется только при перемене.
struct Track {
    std::vector<Row> rows;
    void put(Row row);
};

struct Option {
    bool keep_current = false;
    Action action;
    float score = 0.0f;
    std::size_t text = 0;  // номер в Film::texts
    std::vector<WeighedArgument> arguments;
};

struct Choice {
    Tick tick = 0;
    Option chosen;
    std::vector<Option> rejected;
};

struct Activity {
    Tick tick = 0;
    Action action;
    ActionPhase phase = ActionPhase::Done;
    std::vector<Vec3> route;
};

struct Wounds {
    Tick tick = 0;
    std::vector<Wound> wounds;
};

// Что боец знает. Меняется почти каждый шаг, поэтому берём на каждом решении и четыре раза в секунду,
// а если на странице было бы то же самое, пропускаем. Числа уже округлены, порядок в collect.cpp.
struct Known {
    Tick tick = 0;
    std::vector<std::vector<std::int64_t>> contacts;
    std::vector<std::vector<std::int64_t>> threats;
};

struct FighterFilm {
    Track body;    // шаг, x, y, z в см, градусы, поза, высунулся, состояние тела
    Track ammo;    // шаг, в оружии, в запасе, гранаты, бинты
    Track state;   // шаг, подавление, страх, ступень, усталость, стресс, потеря крови, доверие, опыт в %, без сна в десятых часа
    Track order;   // шаг, приказ, x, y, радиус в см, предел риска, чей голос (-1: дан до боя), причина
    Track lived;   // шаг, сила каждого пережитого в процентах, по порядку MomentKind, потом след прошлых боёв так же
    Track asked;   // шаг, что велел игрок: приказ (0: распоряжается командир), x, y, предел риска, что стало с его словами (Word)
    Track refused; // шаг, почему на последнем решении не стал исполнять приказ: номер в Film::texts. -1: о нём не думал, -2: исполняет
    Track why;     // шаг, чем замысел командира не такой, как у среднего: Motive и MomentKind
    std::vector<Wounds> wounds;
    std::vector<Activity> activity;
    std::vector<Known> known;
    std::vector<Choice> choices;
};

enum class Happening : std::uint8_t { Shot, NearMiss, Hit, Explosion, Incoming, Voice, Reload, SelfAid, Flare, Unheard };

// Что стало со словами игрока: ещё не сказаны командиром, услышаны, боец далеко, не в строю, взялся за приказ.
enum class Word : std::uint8_t { NotSaid, Heard, TooFar, Out, Taken };

struct Mark {
    Tick tick = 0;
    Happening kind = Happening::Shot;
    std::optional<FighterId> cause;
    std::optional<FighterId> target;
    std::int64_t item = -1;  // номер оружия, у Flare номер осветительной мины, у Unheard вид приказа
    Vec3 place;
    std::int64_t detail = 0;  // Hit: часть тела; Flare: сколько шагов горит; Unheard: 1 не в строю, 0 далеко
};

// Отрезок, который снаряд пролетел за шаг.
struct Flight {
    Tick tick = 0;
    std::int64_t weapon = -1;
    Vec3 from;
    Vec3 to;
};

struct Film {
    std::string note;
    std::string file;  // имя файла записи, чтобы было видно, что за бой
    RecordState state = RecordState::Complete;
    int ticks_per_second = 20;
    Tick first_tick = 0;  // больше нуля: что было раньше, неизвестно
    Tick last_tick = 0;
    std::string live;   // пусто: запись. Иначе бой ещё считается, а это пропуск страницы к его продолжению
    std::string title;  // живой бой: как его назвать, у записи для этого есть file
    BattleSetup setup;
    Catalog catalog;
    std::vector<std::string> texts;  // каждая причина один раз
    std::vector<FighterFilm> fighters;
    std::vector<Mark> marks;
    std::vector<Flight> flights;
};

// Если запись оборвана или испорчена, берёт целые шаги, остальное видно по Film::state.
// Нет ни одного целого шага: std::runtime_error.
Film collect_film(BattleRecord& record, std::string note = {}, std::string file = {});

void write_page(const Film& film, std::ostream& out);

class Collector;

// Сколько времени компьютер считал шаги живого боя, с его начала.
struct StepTimes {
    std::int64_t steps = 0;
    std::int64_t total_us = 0;
    std::int64_t longest_us = 0;
    Tick longest_tick = 0;
    std::int64_t late = 0;  // сколько шагов считались дольше, чем длятся в бою
    unsigned threads = 1;
};

// Бой, который ещё считается. Страница получает его кусками, здесь остаётся только то, что ещё не отправлено,
// и последнее известное о каждом бойце: от него считается следующий кусок.
class LiveFilm {
public:
    LiveFilm(const BattleSetup& setup, const Catalog& catalog, std::string title);
    ~LiveFilm();
    LiveFilm(const LiveFilm&) = delete;
    LiveFilm& operator=(const LiveFilm&) = delete;

    void add(const Frame& frame);  // начиная с нулевого шага, подряд
    // Страница с боем в его нынешнем виде. Дальше write_part продолжает именно её.
    void write_page(const std::string& live, std::ostream& out);
    // Всё, что добавилось с прошлой отправки. over: бой кончился.
    void write_part(bool over, const StepTimes& times, std::ostream& out);

private:
    void forget_sent();

    Film film_;
    std::unique_ptr<Collector> collector_;
    std::size_t texts_sent_ = 0;
};

}  // namespace callsign::viewer
