#include <cmath>
#include <concepts>
#include <ostream>
#include <stdexcept>
#include <string_view>

#include "callsign/viewer/viewer.hpp"
#include "film_part.hpp"
#include "numbers.hpp"
#include "page_files.hpp"
#include "words.hpp"

namespace callsign::viewer {
namespace {

// Пишет JSON. Запятые ставит сам.
class Json {
public:
    explicit Json(std::ostream& out) : out_(out) {}

    void open(char bracket) {
        comma();
        out_ << bracket;
        first_ = true;
    }
    void open(std::string_view name, char bracket) {
        key(name);
        open(bracket);
    }
    void close(char bracket) {
        out_ << bracket;
        first_ = false;
    }
    void key(std::string_view name) {
        add(name);
        out_ << ':';
        first_ = true;
    }
    template <std::integral T>
    void add(T value) {
        comma();
        out_ << +value;
    }
    void add(std::string_view text) {
        comma();
        out_ << '"';
        for (const char c : text) {
            const auto code = static_cast<unsigned char>(c);
            // «<» прячем, чтобы текст причины не закрыл тег script.
            if (c == '"' || c == '\\') out_ << '\\' << c;
            else if (code < 0x20 || c == '<') {
                constexpr char hex[] = "0123456789abcdef";
                out_ << "\\u00" << hex[code >> 4] << hex[code & 15];
            } else out_ << c;
        }
        out_ << '"';
    }
    template <class T>
    void field(std::string_view name, const T& value) {
        key(name);
        add(value);
    }
    template <class... T>
    void list(const T&... values) {
        open('[');
        (add(values), ...);
        close(']');
    }

private:
    void comma() {
        if (!first_) out_ << ',';
        first_ = false;
    }
    std::ostream& out_;
    bool first_ = true;
};

constexpr Tick from_start = -1;  // вместо after: страница ещё ничего не знает

// Строки подряд, каждая разницей с прошлой: числа получаются короткими. Строки не позже after у страницы уже есть.
void write_track(Json& json, std::string_view name, const Track& track, Tick after) {
    json.open(name, '[');
    for (std::size_t i = 0; i < track.rows.size(); ++i) {
        if (track.rows[i][0] <= after) continue;
        for (std::size_t c = 0; c < track.rows[i].size(); ++c) {
            json.add(track.rows[i][c] - (i > 0 ? track.rows[i - 1][c] : 0));
        }
    }
    json.close(']');
}

void add_point(Json& json, const Vec3& p) {
    json.add(centimeters(p.x));
    json.add(centimeters(p.y));
}

void write_option(Json& json, const Option& o) {
    json.open('[');
    json.add(static_cast<int>(o.keep_current));
    json.add(static_cast<int>(o.action.kind));
    add_point(json, o.action.target);
    json.add(static_cast<int>(o.action.stance));
    json.add(percent(o.score));
    json.add(o.text);
    json.open('[');
    for (const WeighedArgument& a : o.arguments) {
        json.add(static_cast<int>(a.argument));
        json.add(percent(a.weight));
    }
    json.close(']');
    json.add(o.action.target_stance ? static_cast<int>(*o.action.target_stance) : -1);
    json.close(']');
}

// Строка та же, что на этом месте в прошлый раз: вместо неё ноль.
void write_changed(Json& json, const std::vector<Row>& rows, const std::vector<Row>& before) {
    json.open('[');
    for (std::size_t i = 0; i < rows.size(); ++i) {
        if (i < before.size() && rows[i] == before[i]) {
            json.add(0);
            continue;
        }
        json.open('[');
        for (const std::int64_t v : rows[i]) json.add(v);
        json.close(']');
    }
    json.close(']');
}

// Всё, что меняется у бойца по ходу боя.
void write_changes(Json& json, const FighterFilm& film, Tick after) {
    write_track(json, "body", film.body, after);
    write_track(json, "ammo", film.ammo, after);
    write_track(json, "state", film.state, after);
    write_track(json, "order", film.order, after);
    write_track(json, "lived", film.lived, after);
    write_track(json, "why", film.why, after);
    write_track(json, "asked", film.asked, after);
    write_track(json, "refused", film.refused, after);
    json.open("wounds", '[');
    for (const Wounds& w : film.wounds) {
        if (w.tick <= after) continue;
        json.open('[');
        json.add(w.tick);
        for (const Wound& wound : w.wounds) {
            json.list(static_cast<int>(wound.region), percent(wound.severity), percent(wound.bleeding));
        }
        json.close(']');
    }
    json.close(']');
    json.open("activity", '[');
    for (const Activity& a : film.activity) {
        if (a.tick <= after) continue;
        json.open('[');
        json.add(a.tick);
        json.add(static_cast<int>(a.action.kind));
        add_point(json, a.action.target);
        json.add(static_cast<int>(a.action.stance));
        json.add(static_cast<int>(a.phase));
        json.open('[');
        for (const Vec3& p : a.route) add_point(json, p);
        json.close(']');
        json.close(']');
    }
    json.close(']');
    json.open("known", '[');
    const Known nothing;
    const Known* before = &nothing;
    for (const Known& k : film.known) {
        if (k.tick <= after) {
            before = &k;
            continue;
        }
        json.open('[');
        json.add(k.tick);
        write_changed(json, k.contacts, before->contacts);
        write_changed(json, k.threats, before->threats);
        json.close(']');
        before = &k;
    }
    json.close(']');
    json.open("choices", '[');
    for (const Choice& choice : film.choices) {
        if (choice.tick <= after) continue;
        json.open('[');
        json.add(choice.tick);
        write_option(json, choice.chosen);
        json.open('[');
        for (const Option& o : choice.rejected) write_option(json, o);
        json.close(']');
        json.close(']');
    }
    json.close(']');
}

void write_fighter(Json& json, const FighterSpec& spec, const FighterFilm& film) {
    json.open('{');
    json.field("name", spec.name);
    json.field("side", static_cast<int>(spec.side));
    json.field("weapon", spec.loadout.weapon == WeaponId{} ? -1 : std::int64_t{spec.loadout.weapon.value});
    json.key("character");
    const Character& c = spec.character;
    json.list(percent(c.composure), percent(c.discipline), percent(c.initiative), percent(c.care), percent(c.observation),
              percent(c.endurance));
    write_changes(json, film, from_start);
    json.close('}');
}

void write_map(Json& json, const MapDesc& map) {
    const int width = map.tiles_x * map.tile_cells;
    const int height = map.tiles_y * map.tile_cells;
    json.open("map", '{');
    json.field("cell_mm", rounded(map.cell_m, 1000.0));
    json.field("width", width);
    json.field("height", height);
    // Построчно с юга: высота в см, сколько раз подряд.
    json.open("heights", '[');
    std::int64_t last = 0;
    std::int64_t count = 0;
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            const MapTile& tile = map.tiles.at(static_cast<std::size_t>(y / map.tile_cells * map.tiles_x + x / map.tile_cells));
            const std::int64_t h =
                centimeters(tile.heights.at(static_cast<std::size_t>(y % map.tile_cells * map.tile_cells + x % map.tile_cells)));
            if (count > 0 && h != last) {
                json.add(last);
                json.add(count);
                count = 0;
            }
            last = h;
            ++count;
        }
    }
    if (count > 0) {
        json.add(last);
        json.add(count);
    }
    json.close(']');
    json.open("obstacles", '[');
    for (const Obstacle& o : map.obstacles) {
        json.list(centimeters(o.min.x), centimeters(o.min.y), centimeters(o.max.x), centimeters(o.max.y), centimeters(o.max.z),
                  static_cast<int>(o.material));
    }
    json.close(']');
    json.open("tripwires", '[');
    for (const Tripwire& wire : map.tripwires) json.list(centimeters(wire.from.x), centimeters(wire.from.y), centimeters(wire.to.x), centimeters(wire.to.y));
    json.close(']');
    json.close('}');
}

template <class Enum>
void write_words(Json& json, std::string_view name, Enum last) {
    json.open(name, '[');
    for (int i = 0; i <= static_cast<int>(last); ++i) json.add(word(static_cast<Enum>(i)));
    json.close(']');
}

template <class Item>
void write_names(Json& json, std::string_view name, const std::vector<Item>& items) {
    json.open(name, '[');
    for (const Item& item : items) json.add(item.name);
    json.close(']');
}

std::string_view word(RecordState state) {
    switch (state) {
        case RecordState::Complete: return "complete";
        case RecordState::Torn: return "torn";
        case RecordState::Damaged: return "damaged";
    }
    return "damaged";
}

// Состав по старшинству и задача отделения.
void write_squads(Json& json, const std::vector<SquadSpec>& squads) {
    json.key("squads");
    json.open('[');
    for (const SquadSpec& squad : squads) {
        json.open('{');
        json.key("members");
        json.open('[');
        for (const FighterId id : squad.members) json.add(id.value);
        json.close(']');
        json.key("task");
        json.list(static_cast<int>(squad.task.kind), centimeters(squad.task.place.x), centimeters(squad.task.place.y),
                  centimeters(squad.task.radius_m), static_cast<int>(squad.task.risk));
        json.close('}');
    }
    json.close(']');
}

void write_events(Json& json, const Film& film, Tick after) {
    const auto who = [](const std::optional<FighterId>& id) { return id ? std::int64_t{id->value} : -1; };
    json.open("marks", '[');
    for (const Mark& m : film.marks) {
        if (m.tick <= after) continue;
        json.list(m.tick, static_cast<int>(m.kind), who(m.cause), who(m.target), m.item, centimeters(m.place.x),
                  centimeters(m.place.y), m.detail);
    }
    json.close(']');
    json.open("flights", '[');
    for (const Flight& f : film.flights) {
        if (f.tick <= after) continue;
        json.list(f.tick, f.weapon, centimeters(f.from.x), centimeters(f.from.y), centimeters(f.to.x), centimeters(f.to.y));
    }
    json.close(']');
}

void write_film(Json& json, const Film& film) {
    json.open('{');
    json.field("note", film.note);
    json.field("file", film.file);
    json.field("state", word(film.state));
    json.field("ticks_per_second", film.ticks_per_second);
    json.field("first_tick", film.first_tick);
    json.field("last_tick", film.last_tick);
    json.field("live", film.live);
    json.field("title", film.title);
    json.field("light", percent(film.setup.environment.light));
    json.field("haze_m", rounded(film.setup.environment.haze_visibility_m, 1.0));
    write_map(json, film.setup.map);

    json.open("words", '{');
    write_words(json, "action", ActionKind::BandageOther);
    write_words(json, "phase", ActionPhase::Interrupted);
    write_words(json, "argument", Argument::Cover);
    write_words(json, "stance", Stance::Prone);
    write_words(json, "condition", Condition::Dead);
    write_words(json, "fear", FearStage::Apathetic);
    write_words(json, "order", OrderKind::Withdraw);
    write_words(json, "why_order", OrderReason::Player);
    write_words(json, "motive", Motive::Lived);
    write_words(json, "moment", MomentKind::Voice);
    write_words(json, "risk", RiskLimit::AtAnyCost);
    write_words(json, "region", BodyRegion::Leg);
    write_words(json, "material", Material::Foliage);
    write_words(json, "protection", Protection::Jamming);
    write_words(json, "respond", CanRespond::Yes);
    write_names(json, "weapon", film.catalog.weapons);
    write_names(json, "threat", film.catalog.threats);
    json.close('}');

    json.open("texts", '[');
    for (const std::string& line : film.texts) json.add(line);
    json.close(']');

    json.open("fighters", '[');
    for (std::size_t i = 0; i < film.fighters.size(); ++i) write_fighter(json, film.setup.fighters[i], film.fighters[i]);
    json.close(']');
    write_squads(json, film.setup.squads);

    write_events(json, film, from_start);
    json.close('}');
}

}  // namespace

void write_film_part(const Film& film, Tick after, std::size_t texts_from, bool over, const StepTimes& times, std::ostream& out) {
    Json json(out);
    json.open('{');
    json.field("last_tick", film.last_tick);
    json.field("over", static_cast<int>(over));
    json.key("times");
    json.list(times.steps, times.total_us, times.longest_us, times.longest_tick, times.late, times.threads);
    json.open("texts", '[');
    for (std::size_t i = texts_from; i < film.texts.size(); ++i) json.add(film.texts[i]);
    json.close(']');
    json.open("fighters", '[');
    for (const FighterFilm& f : film.fighters) {
        json.open('{');
        write_changes(json, f, after);
        json.close('}');
    }
    json.close(']');
    write_events(json, film, after);
    json.close('}');
}

void write_page(const Film& film, std::ostream& out) {
    std::string_view rest = page_html();
    const auto until = [&](std::string_view mark) {
        const std::size_t at = rest.find(mark);
        if (at == std::string_view::npos) throw std::logic_error("на странице нет места " + std::string(mark));
        out << rest.substr(0, at);
        rest.remove_prefix(at + mark.size());
    };
    until("/*page.css*/");
    out << page_css();
    until("/*film*/");
    Json json(out);
    write_film(json, film);
    until("/*battle.js*/");
    out << battle_js();
    until("/*view.js*/");
    out << view_js();
    out << rest;
}

}  // namespace callsign::viewer
