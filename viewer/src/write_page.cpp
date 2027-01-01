#include <cmath>
#include <concepts>
#include <ostream>
#include <stdexcept>
#include <string_view>

#include "callsign/viewer/viewer.hpp"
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
    void none() {
        comma();
        out_ << "null";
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

// Строки подряд, каждая разницей с прошлой: числа получаются короткими.
void write_track(Json& json, std::string_view name, const Track& track) {
    json.key(name);
    json.open('[');
    for (std::size_t i = 0; i < track.rows.size(); ++i) {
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
    json.close(']');
}

void write_known(Json& json, const Known& known) {
    json.open('[');
    json.add(known.tick);
    json.open('[');
    for (const Contact& c : known.contacts) {
        json.open('[');
        json.add(c.subject ? std::int64_t{c.subject->value} : -1);
        json.add(c.side ? static_cast<int>(*c.side) : -1);
        add_point(json, c.last_position);
        json.add(centimeters(c.position_error_m));
        json.add(percent(c.confidence));
        json.add(c.last_noticed);
        json.add(c.condition ? static_cast<int>(*c.condition) : -1);
        json.close(']');
    }
    json.close(']');
    json.open('[');
    for (const Threat& t : known.threats) {
        json.open('[');
        json.add(t.type == ThreatTypeId{} ? -1 : std::int64_t{t.type.value});
        json.add(degrees(std::atan2(t.direction.y, t.direction.x)));
        json.add(degrees(t.direction_error_rad));
        json.add(percent(t.confidence));
        json.add(percent(t.danger));
        if (t.time_to_react_s) json.add(rounded(*t.time_to_react_s, 10.0));
        else json.none();
        json.add(static_cast<int>(t.can_respond));
        json.open('[');
        for (const Protection p : t.saved_by) json.add(static_cast<int>(p));
        json.close(']');
        if (t.source) add_point(json, *t.source);
        json.close(']');
    }
    json.close(']');
    json.close(']');
}

void write_fighter(Json& json, const FighterSpec& spec, const FighterFilm& film) {
    json.open('{');
    json.key("name");
    json.add(spec.name);
    json.key("side");
    json.add(static_cast<int>(spec.side));
    json.key("weapon");
    json.add(spec.loadout.weapon == WeaponId{} ? -1 : std::int64_t{spec.loadout.weapon.value});
    json.key("character");
    const Character& c = spec.character;
    json.list(percent(c.composure), percent(c.discipline), percent(c.initiative), percent(c.care), percent(c.observation),
              percent(c.endurance));
    write_track(json, "body", film.body);
    write_track(json, "ammo", film.ammo);
    write_track(json, "state", film.state);
    write_track(json, "order", film.order);
    json.key("wounds");
    json.open('[');
    for (const Wounds& w : film.wounds) {
        json.open('[');
        json.add(w.tick);
        for (const Wound& wound : w.wounds) {
            json.list(static_cast<int>(wound.region), percent(wound.severity), percent(wound.bleeding));
        }
        json.close(']');
    }
    json.close(']');
    json.key("activity");
    json.open('[');
    for (const Activity& a : film.activity) {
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
    json.key("known");
    json.open('[');
    for (const Known& k : film.known) write_known(json, k);
    json.close(']');
    json.key("choices");
    json.open('[');
    for (const Choice& choice : film.choices) {
        json.open('[');
        json.add(choice.tick);
        write_option(json, choice.chosen);
        json.open('[');
        for (const Option& o : choice.rejected) write_option(json, o);
        json.close(']');
        json.close(']');
    }
    json.close(']');
    json.close('}');
}

void write_map(Json& json, const MapDesc& map) {
    const int width = map.tiles_x * map.tile_cells;
    const int height = map.tiles_y * map.tile_cells;
    json.key("map");
    json.open('{');
    json.key("cell_mm");
    json.add(rounded(map.cell_m, 1000.0));
    json.key("width");
    json.add(width);
    json.key("height");
    json.add(height);
    // Построчно с юга: высота в см, сколько раз подряд.
    json.key("heights");
    json.open('[');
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
    json.key("obstacles");
    json.open('[');
    for (const Obstacle& o : map.obstacles) {
        json.list(centimeters(o.min.x), centimeters(o.min.y), centimeters(o.max.x), centimeters(o.max.y), centimeters(o.max.z),
                  static_cast<int>(o.material));
    }
    json.close(']');
    json.close('}');
}

template <class Enum>
void write_words(Json& json, std::string_view name, Enum last) {
    json.key(name);
    json.open('[');
    for (int i = 0; i <= static_cast<int>(last); ++i) json.add(word(static_cast<Enum>(i)));
    json.close(']');
}

template <class Item>
void write_names(Json& json, std::string_view name, const std::vector<Item>& items) {
    json.key(name);
    json.open('[');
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

void write_film(Json& json, const Film& film) {
    json.open('{');
    json.key("note");
    json.add(film.note);
    json.key("file");
    json.add(film.file);
    json.key("state");
    json.add(word(film.state));
    json.key("ticks_per_second");
    json.add(film.ticks_per_second);
    json.key("last_tick");
    json.add(film.last_tick);
    json.key("light");
    json.add(percent(film.setup.environment.light));
    json.key("haze_m");
    json.add(rounded(film.setup.environment.haze_visibility_m, 1.0));
    write_map(json, film.setup.map);

    json.key("words");
    json.open('{');
    write_words(json, "action", ActionKind::BandageSelf);
    write_words(json, "phase", ActionPhase::Interrupted);
    write_words(json, "argument", Argument::Cover);
    write_words(json, "stance", Stance::Prone);
    write_words(json, "condition", Condition::Dead);
    write_words(json, "fear", FearStage::Apathetic);
    write_words(json, "order", OrderKind::Withdraw);
    write_words(json, "risk", RiskLimit::AtAnyCost);
    write_words(json, "region", BodyRegion::Leg);
    write_words(json, "material", Material::Foliage);
    write_words(json, "protection", Protection::Jamming);
    write_words(json, "respond", CanRespond::Yes);
    write_names(json, "weapon", film.catalog.weapons);
    write_names(json, "threat", film.catalog.threats);
    json.close('}');

    json.key("texts");
    json.open('[');
    for (const std::string& line : film.texts) json.add(line);
    json.close(']');

    json.key("fighters");
    json.open('[');
    for (std::size_t i = 0; i < film.fighters.size(); ++i) write_fighter(json, film.setup.fighters[i], film.fighters[i]);
    json.close(']');

    const auto who = [](const std::optional<FighterId>& id) { return id ? std::int64_t{id->value} : -1; };
    json.key("marks");
    json.open('[');
    for (const Mark& m : film.marks) {
        json.list(m.tick, static_cast<int>(m.kind), who(m.cause), who(m.target), m.item, centimeters(m.place.x),
                  centimeters(m.place.y), m.detail);
    }
    json.close(']');
    json.key("flights");
    json.open('[');
    for (const Flight& f : film.flights) {
        json.list(f.tick, f.weapon, centimeters(f.from.x), centimeters(f.from.y), centimeters(f.to.x), centimeters(f.to.y));
    }
    json.close(']');
    json.close('}');
}

}  // namespace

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
