#include "callsign/data/loader.hpp"

#include <algorithm>
#include <cmath>
#include <vector>

#include "toml_file.hpp"

namespace callsign {
namespace {

namespace fs = std::filesystem;

template <class Value, std::size_t Count>
using Words = std::array<std::pair<std::string_view, Value>, Count>;

constexpr Words<WeaponKind, 3> weapon_kinds{{
    {"small_arm", WeaponKind::SmallArm},
    {"grenade", WeaponKind::Grenade},
    {"mortar", WeaponKind::Mortar},
}};

constexpr Words<Protection, 9> protections{{
    {"parapet", Protection::Parapet},
    {"trench", Protection::Trench},
    {"overhead", Protection::Overhead},
    {"concealment", Protection::Concealment},
    {"stand_still", Protection::StandStill},
    {"go_around", Protection::GoAround},
    {"smoke", Protection::Smoke},
    {"net", Protection::Net},
    {"jamming", Protection::Jamming},
}};

constexpr Words<CanRespond, 4> responses{{
    {"no", CanRespond::No},
    {"rarely", CanRespond::Rarely},
    {"sometimes", CanRespond::Sometimes},
    {"yes", CanRespond::Yes},
}};

constexpr Words<Side, 2> sides{{{"ours", Side::Ours}, {"theirs", Side::Theirs}}};

constexpr Words<PersonalFear, 3> personal_fears{{
    {"close_blast", PersonalFear::CloseBlast},
    {"being_alone", PersonalFear::BeingAlone},
    {"being_late", PersonalFear::BeingLate},
}};

constexpr Words<Material, 6> materials{{
    {"soil", Material::Soil},
    {"wood", Material::Wood},
    {"brick", Material::Brick},
    {"concrete", Material::Concrete},
    {"metal", Material::Metal},
    {"foliage", Material::Foliage},
}};

constexpr Words<Stance, 3> stances{{
    {"standing", Stance::Standing},
    {"crouching", Stance::Crouching},
    {"prone", Stance::Prone},
}};

constexpr Limits unit{0.0, 1.0};

template <class Item>
Item* find(std::vector<Item>& items, const std::string& name) {
    const auto found = std::find_if(items.begin(), items.end(), [&](const Item& item) { return item.name == name; });
    return found == items.end() ? nullptr : &*found;
}

void add_numbers(const TomlFile& file, const toml::table& record, ParameterTable& into) {
    if (const toml::node* numbers = record.get("numbers")) file.read_numbers(file.as_table(*numbers, "numbers"), into);
}

void read_kind(const TomlFile& file, const toml::table& record, WeaponType& weapon) {
    file.allow_only(record, {"name", "kind", "numbers"});
    weapon.kind = file.choice(file.require(record, "kind"), "kind", weapon_kinds);
}

void read_kind(const TomlFile& file, const toml::table& record, ThreatType& threat) {
    file.allow_only(record, {"name", "saved_by", "can_respond", "numbers"});
    threat.can_respond = file.choice(file.require(record, "can_respond"), "can_respond", responses);
    const toml::node& saved_by = file.require(record, "saved_by");
    const toml::array* list = saved_by.as_array();
    if (!list) file.fail(saved_by, "saved_by: нужен список");
    for (const toml::node& item : *list) threat.saved_by.push_back(file.choice(item, "saved_by", protections));
}

void read_kind(const TomlFile& file, const toml::table& record, FlareType&) { file.allow_only(record, {"name", "numbers"}); }

// Список из common задаёт записи и их порядок, то есть номера. Остальные файлы только добавляют числа.
template <class Item>
std::vector<Item> read_list(const fs::path& data_dir, const std::vector<fs::path>& part_dirs, std::string_view field,
                            const char* file_name) {
    std::vector<Item> items;
    const TomlFile common(data_dir / "common" / file_name, {"sources", field});
    common.for_each_required(field, [&](const toml::table& record) {
        Item item;
        item.name = common.text(record, "name");
        if (find(items, item.name)) common.fail(record, item.name + ": такая запись уже есть");
        read_kind(common, record, item);
        add_numbers(common, record, item.numbers);
        items.push_back(std::move(item));
    });
    for (const fs::path& dir : part_dirs) {
        if (!fs::exists(dir / file_name)) continue;
        const TomlFile file(dir / file_name, {"sources", field});
        file.for_each(field, [&](const toml::table& record) {
            file.allow_only(record, {"name", "numbers"});
            const std::string name = file.text(record, "name");
            Item* item = find(items, name);
            if (!item) file.fail(record, name + ": такой записи нет в common/" + file_name);
            add_numbers(file, record, item->numbers);
        });
    }
    return items;
}

WeaponId find_weapon(const TomlFile& file, const toml::table& record, std::string_view field, WeaponKind kind,
                     const Catalog& catalog) {
    const toml::node& node = file.require(record, field);
    const std::string name = file.text(node, field);
    for (std::size_t i = 0; i < catalog.weapons.size(); ++i) {
        if (catalog.weapons[i].name != name) continue;
        if (catalog.weapons[i].kind != kind) file.fail(node, std::string(field) + ": " + name + " сюда не подходит");
        return {static_cast<std::uint32_t>(i)};
    }
    file.fail(node, std::string(field) + ": в каталоге нет оружия " + name);
}

BodyShapes read_body(const fs::path& path) {
    const TomlFile file(path, {"sources", "marks", "shape"});
    file.check_marks({"eye_m", "muzzle_m", "top_m", "half_width_m", "half_length_m"});
    BodyShapes shapes;
    file.for_each_required("shape", [&](const toml::table& record) {
        file.allow_only(record, {"stance", "exposed", "eye_m", "muzzle_m", "top_m", "half_width_m", "half_length_m"});
        const Stance stance = file.choice(file.require(record, "stance"), "stance", stances);
        const bool exposed = file.flag(record, "exposed");
        if (shapes.contains(stance, exposed)) file.fail(record, "размеры для этой позы уже заданы");
        const auto size = [&](std::string_view field) {
            return static_cast<float>(file.marked_number(record, field, {0.01, 3.0}));
        };
        const BodyShape shape{size("eye_m"), size("muzzle_m"), size("top_m"), size("half_width_m"), size("half_length_m")};
        if (!(shape.muzzle_m < shape.eye_m && shape.eye_m < shape.top_m)) {
            file.fail(record, "должно быть muzzle_m < eye_m < top_m");
        }
        shapes.set(stance, exposed, shape);
    });
    for (const auto& [name, stance] : stances) {
        for (const bool exposed : {false, true}) {
            if (!shapes.contains(stance, exposed)) {
                file.fail(file.root(), "нет размеров для позы " + std::string(name) + ", exposed = " + (exposed ? "true" : "false"));
            }
        }
    }
    return shapes;
}

// В файле черты от 1 до 5, где 3 это «как у большинства». В коде от 0 до 1.
float trait(const TomlFile& file, const toml::table& record, std::string_view field) {
    return static_cast<float>((file.marked_number(record, field, {1.0, 5.0}) - 1.0) / 4.0);
}

FighterSpec read_fighter(const TomlFile& file, const toml::table& record, const Catalog& catalog) {
    file.allow_only(record, {"name", "side", "weapon", "rounds_loaded", "rounds_spare", "grenade", "grenades", "bandages",
                             "composure", "discipline", "initiative", "care", "observation", "endurance", "experience",
                             "stress", "trust_in_commander", "fatigue", "hours_awake", "friend", "personal_fear"});
    FighterSpec fighter;
    fighter.name = file.text(record, "name");
    fighter.person = fighter.name;
    if (record.contains("friend")) fighter.friend_name = file.text(record, "friend");
    fighter.side = file.choice(file.require(record, "side"), "side", sides);

    Loadout& loadout = fighter.loadout;
    loadout.weapon = find_weapon(file, record, "weapon", WeaponKind::SmallArm, catalog);
    loadout.rounds_loaded = file.marked_count(record, "rounds_loaded");
    loadout.rounds_spare = file.marked_count(record, "rounds_spare");
    loadout.grenades = file.marked_count(record, "grenades");
    if (loadout.grenades > 0 || record.contains("grenade")) {
        loadout.grenade = find_weapon(file, record, "grenade", WeaponKind::Grenade, catalog);
    }
    loadout.bandages = file.marked_count(record, "bandages");

    fighter.character = {
        .composure = trait(file, record, "composure"),
        .discipline = trait(file, record, "discipline"),
        .initiative = trait(file, record, "initiative"),
        .care = trait(file, record, "care"),
        .observation = trait(file, record, "observation"),
        .endurance = trait(file, record, "endurance"),
    };
    if (const toml::node* fear = record.get("personal_fear")) {
        fighter.character.personal_fear = file.choice(*fear, "personal_fear", personal_fears);
    }

    FighterState& state = fighter.state;
    state.experience = static_cast<float>(file.marked_number(record, "experience", unit));
    state.stress = static_cast<float>(file.marked_number(record, "stress", unit));
    state.trust_in_commander = static_cast<float>(file.marked_number(record, "trust_in_commander", unit));
    state.fatigue = static_cast<float>(file.marked_number(record, "fatigue", unit));
    state.hours_awake = static_cast<float>(file.marked_number(record, "hours_awake", {0.0, 1000.0}));
    return fighter;
}

// Полоса земли на заданной высоте вдоль отрезка: окоп, бруствер, лощина. Концы круглые, чтобы ломаная линия
// смыкалась без щелей. По бокам высота плавно переходит в прежнюю на ширине slope_m.
void lay_strip(const TomlFile& file, const toml::table& record, MapDesc& map) {
    file.allow_only(record, {"from_m", "to_m", "width_m", "height_m", "slope_m"});
    const auto from = file.marked_point<2>(record, "from_m");
    const auto to = file.marked_point<2>(record, "to_m");
    // Полоса уже клетки могла бы пройти между центрами и пропасть.
    const double half_width = file.marked_number(record, "width_m", {static_cast<double>(map.cell_m), 1000.0}) / 2.0;
    const double height = file.marked_number(record, "height_m", {-100.0, 1000.0});
    const double slope = file.marked_number(record, "slope_m", {0.0, 1000.0});

    const double along_x = to[0] - from[0];
    const double along_y = to[1] - from[1];
    const double length_squared = along_x * along_x + along_y * along_y;
    bool on_map = false;
    for (MapTile& tile : map.tiles) {
        for (std::size_t i = 0; i < tile.heights.size(); ++i) {
            const int column = static_cast<int>(i) % map.tile_cells;
            const int row = static_cast<int>(i) / map.tile_cells;
            const double x = (tile.x * map.tile_cells + column + 0.5) * static_cast<double>(map.cell_m);
            const double y = (tile.y * map.tile_cells + row + 0.5) * static_cast<double>(map.cell_m);
            const double dot = (x - from[0]) * along_x + (y - from[1]) * along_y;
            const double t = length_squared > 0.0 ? std::clamp(dot / length_squared, 0.0, 1.0) : 0.0;
            const double dx = x - from[0] - t * along_x;
            const double dy = y - from[1] - t * along_y;
            const double outside = std::sqrt(dx * dx + dy * dy) - half_width;
            if (outside > 0.0 && outside >= slope) continue;
            on_map = true;
            const double share = outside > 0.0 ? 1.0 - outside / slope : 1.0;
            const double before = static_cast<double>(tile.heights[i]);
            tile.heights[i] = static_cast<float>(before + (height - before) * share);
        }
    }
    if (!on_map) file.fail(record, "полоса целиком за краем карты");
}

Obstacle read_obstacle(const TomlFile& file, const toml::table& record, const MapDesc& map) {
    file.allow_only(record, {"min_m", "max_m", "material"});
    const auto min = file.marked_point<3>(record, "min_m");
    const auto max = file.marked_point<3>(record, "max_m");
    for (std::size_t i = 0; i < 3; ++i) {
        if (!(min[i] < max[i])) file.fail(record, "min_m должно быть меньше max_m по каждой оси");
    }
    if (max[0] <= 0.0 || max[1] <= 0.0 || min[0] >= static_cast<double>(map.width_m()) ||
        min[1] >= static_cast<double>(map.depth_m())) {
        file.fail(record, "препятствие целиком за краем карты");
    }
    const auto point = [](const std::array<double, 3>& p) {
        return Vec3{static_cast<float>(p[0]), static_cast<float>(p[1]), static_cast<float>(p[2])};
    };
    return {point(min), point(max), file.choice(file.require(record, "material"), "material", materials)};
}

class TomlData final : public DataLoader {
public:
    ParameterTable load_parameters(const fs::path& path) const override {
        const TomlFile file(path, {"sources", "numbers"});
        ParameterTable result;
        add_numbers(file, file.root(), result);
        return result;
    }

    Catalog load_catalog(const fs::path& data_dir) const override {
        std::vector<fs::path> part_dirs;
        std::error_code error;
        for (fs::directory_iterator it(data_dir, error), end; !error && it != end; it.increment(error)) {
            if (it->is_directory() && it->path().filename() != "common") part_dirs.push_back(it->path());
        }
        if (error) throw DataError(data_dir, 0, "папка не читается");
        std::sort(part_dirs.begin(), part_dirs.end());  // порядок в папке у каждой системы свой
        return {read_list<WeaponType>(data_dir, part_dirs, "weapon", "weapons.toml"),
                read_list<ThreatType>(data_dir, part_dirs, "threat", "threats.toml"),
                read_body(data_dir / "common" / "body.toml"),
                read_list<FlareType>(data_dir, part_dirs, "flare", "flares.toml")};
    }

    std::vector<FighterSpec> load_fighters(const fs::path& path, const Catalog& catalog) const override {
        const TomlFile file(path, {"sources", "marks", "fighter"});
        file.check_marks({"rounds_loaded", "rounds_spare", "grenades", "bandages", "composure", "discipline", "initiative",
                          "care", "observation", "endurance", "experience", "stress", "trust_in_commander", "fatigue",
                          "hours_awake"});
        std::vector<FighterSpec> fighters;
        file.for_each_required("fighter", [&](const toml::table& record) {
            FighterSpec fighter = read_fighter(file, record, catalog);
            if (find(fighters, fighter.name)) file.fail(record, fighter.name + ": такой боец уже есть");
            fighters.push_back(std::move(fighter));
        });
        // Друг может стоять в файле ниже, поэтому сверяем, когда прочитаны все.
        file.for_each("fighter", [&](const toml::table& record) {
            const toml::node* node = record.get("friend");
            if (!node) return;
            const std::string name = file.text(*node, "friend");
            if (!find(fighters, name)) file.fail(*node, "friend: нет бойца " + name);
            if (name == file.text(record, "name")) file.fail(*node, "friend: боец не может быть другом самому себе");
        });
        return fighters;
    }

    MapDesc load_map(const fs::path& path) const override {
        const TomlFile file(path, {"sources", "marks", "size_m", "base_height_m", "strip", "obstacle"});
        file.check_marks({"size_m", "base_height_m", "from_m", "to_m", "width_m", "height_m", "slope_m", "min_m", "max_m"});
        // Предел: карта 2 на 2 км занимает 256 МБ. Больше пока не нужно, а лишний ноль в файле съел бы всю память.
        const auto size = file.marked_point<2>(file.root(), "size_m", {1.0, 2000.0});
        MapDesc map = make_flat_map(static_cast<float>(size[0]), static_cast<float>(size[1]));
        if (static_cast<double>(map.width_m()) != size[0] || static_cast<double>(map.depth_m()) != size[1]) {
            file.fail(file.require(file.root(), "size_m"), "size_m: стороны должны делиться на участки по 25 м");
        }
        const auto base = static_cast<float>(file.marked_number(file.root(), "base_height_m", {-100.0, 1000.0}));
        for (MapTile& tile : map.tiles) std::fill(tile.heights.begin(), tile.heights.end(), base);
        // Полосы ложатся по порядку: следующая поверх предыдущей.
        file.for_each("strip", [&](const toml::table& record) { lay_strip(file, record, map); });
        file.for_each("obstacle", [&](const toml::table& record) { map.obstacles.push_back(read_obstacle(file, record, map)); });
        return map;
    }
};

}  // namespace

std::unique_ptr<DataLoader> make_data() { return std::make_unique<TomlData>(); }

}  // namespace callsign
