#include "setups.hpp"

#include <algorithm>
#include <stdexcept>

#include "big_battle.hpp"
#include "callsign/app/assemble.hpp"
#include "callsign/terrain/terrain.hpp"

namespace callsign::live {
namespace {

constexpr float north = 1.57079633f;

struct Spot {
    const char* name;  // кто из data/common/fighters.toml, а у противника чьё у него оружие
    Vec2 place;
};

// Вторая позиция слева, первая справа. Те же места проверяет tests/maps, кроме места Якоря.
constexpr Spot our_spots[] = {{"Сыч", {19.5f, 34.25f}}, {"Лис", {26, 31}},      {"Якорь", {35, 34.75f}},   {"Малёк", {39, 32.25f}},
                              {"Спичка", {60, 32}},     {"Кремень", {66, 34}}, {"Мастер", {68, 33.25f}}, {"Док", {81, 33.75f}}};
// Восемь идут из лощины, четверо прикрывают их огнём из посадки. Отделение это восемь подряд, поэтому идущие первые.
constexpr Spot their_spots[] = {{"Лис", {58, 88}}, {"Лис", {59, 90}}, {"Лис", {58, 92}},     {"Лис", {60, 92}},
                                {"Лис", {60, 94}}, {"Лис", {61, 96}}, {"Лис", {62, 97}},     {"Лис", {62, 99}},
                                {"Кремень", {14, 88}}, {"Лис", {15.5f, 91}}, {"Лис", {12, 90}}, {"Лис", {10, 93}}};
static_assert(std::size(our_spots) == most_ours && std::size(their_spots) == most_theirs);
constexpr std::size_t attackers = 8;
constexpr Vec2 attack_goal{49, 34};
// Изломы и концы окопов с карты, слева направо.
constexpr Vec2 trenches[] = {{18, 35}, {26, 31}, {35, 35}, {41, 31}, {49, 34}, {57, 31}, {66, 34}, {74, 31}, {84, 35}};
// Подходы к нашему окопу из принятой сцены: посадкой, лощиной, полем.
constexpr Vec2 approaches[] = {{14, 62}, {52, 68}, {82, 70}};
// Они же для нападающих, от лощины до места, где врываться: посадкой к левому краю, прямо к недорытому ходу, полем к правому краю.
const std::vector<std::vector<Vec2>> attack_ways = {{{58, 84}, {60, 96}, {40, 97}, {16, 97}, {10, 82}, {10, 62}, {11, 45}, {18, 35}}, {{54, 72}, {52, 60}, {49, 34}}, {{70, 84}, {80, 76}, {88, 62}, {88, 46}, {84, 35}}};
// И глазами обороны: откуда подход виден или слышен и где кончается у своего окопа.
const std::vector<std::vector<Vec2>> watched_ways = {{{16, 97}, {10, 82}, {10, 62}, {11, 45}, {18, 35}}, {{54, 72}, {52, 60}, {49, 34}}, {{80, 76}, {88, 62}, {88, 46}, {84, 35}}};
constexpr Vec2 our_rally{66, 24}, their_rally{60, 86}, fire_rally{12, 95};

// Отделения с задачей и местом отхода. Командирам нападающих до боя показали, где окопы: кто в них, они не знают.
template <class OnGround>
void form_squads(BattleSetup& setup, OnGround on_ground) {
    const auto fighters_of = [&](Side side) {
        std::vector<FighterId> ids;
        for (std::uint32_t i = 0; i < setup.fighters.size(); ++i) {
            if (setup.fighters[i].side == side) ids.push_back({i});
        }
        return ids;
    };
    std::vector<FighterId> ours = fighters_of(Side::Ours), assault = fighters_of(Side::Theirs), fire;
    const auto master = std::ranges::find_if(ours, [&](FighterId id) { return setup.fighters[id.value].name == "Мастер"; });
    if (master != ours.end()) std::rotate(ours.begin(), master, master + 1);
    std::vector<Vec3> shown;
    for (const Vec2 trench : trenches) shown.push_back(on_ground(trench));
    if (assault.size() > attackers) {
        fire.assign(assault.begin() + attackers, assault.end());
        assault.resize(attackers);
    }
    const auto add_ways = [&](SquadSpec& squad, const std::vector<std::vector<Vec2>>& ways) {
        for (const auto& way : ways) {
            std::vector<Vec3>& known = squad.ways.emplace_back();
            for (const Vec2 place : way) known.push_back(on_ground(place));
        }
    };
    SquadSpec defence{ours, {OrderKind::Hold, on_ground({50, 33}), 8.0f, RiskLimit::SparePeople}, on_ground(our_rally)};
    for (const Vec2 place : approaches) defence.approaches.push_back(on_ground(place));
    const auto doctor = std::ranges::find_if(ours, [&](FighterId id) { return setup.fighters[id.value].name == "Док"; });
    if (doctor != ours.end()) defence.medic = *doctor;
    defence.radio = true;
    add_ways(defence, watched_ways);
    defence.trench = shown;
    setup.squads.push_back(std::move(defence));
    const auto helpers = fire.empty() ? std::nullopt : std::optional(setup.fighters[fire.front().value].pose.position);
    setup.squads.push_back({assault, {OrderKind::Take, on_ground(attack_goal), 6.0f, RiskLimit::Normal}, on_ground(their_rally), std::nullopt, helpers, {}, std::nullopt, true, {}, shown});
    add_ways(setup.squads.back(), attack_ways);
    if (!fire.empty()) setup.squads.push_back({fire, {OrderKind::Cover, on_ground(attack_goal), 6.0f, RiskLimit::Normal}, on_ground(fire_rally), on_ground(their_rally), std::nullopt, {}, std::nullopt, true, {}, shown});
    for (SquadSpec& squad : setup.squads) {
        for (const FighterId id : squad.members) squad.firepower.push_back(static_cast<float>(setup.fighters[id.value].loadout.rounds_loaded));
    }
}

// О противнике ничего не известно заранее, поэтому люди у него в каждом бою разные. Чаще всего средние, крайности редки.
void draw_person(FighterSpec& fighter, Random random) {
    const auto trait = [&] { return 0.5f * (random.unit() + random.unit()); };
    Character& c = fighter.character;
    for (float* quality : {&c.composure, &c.discipline, &c.initiative, &c.care, &c.observation, &c.endurance}) *quality = trait();
    fighter.state = {};
    fighter.state.experience = trait();
}

// Тот же человек из прошлого боя: с его чертами и со всем, что пережил. false: его там не было.
bool bring_back(FighterSpec& fighter, const std::vector<FighterSpec>& veterans) {
    const auto same = std::ranges::find(veterans, fighter.name, &FighterSpec::name);
    if (same == veterans.end()) return false;
    fighter.character = same->character;
    fighter.state = same->state;
    return true;
}

BattleSetup prototype(const Wish& wish, const Catalog& catalog, const std::filesystem::path& data_dir, const std::vector<FighterSpec>& veterans) {
    const auto loader = make_data_loader();
    const std::vector<FighterSpec> people = loader->load_fighters(data_dir / "common/fighters.toml", catalog);
    BattleSetup setup;
    setup.seed = wish.seed;
    setup.map = loader->load_map(data_dir / "maps/prototype.toml");
    setup.environment.light = 0.3f;
    setup.environment.haze_visibility_m = 80.0f;
    const auto land = make_terrain(setup.map);
    const auto on_ground = [&](Vec2 p) { return Vec3{p.x, p.y, land->height_at(p)}; };
    const auto fighter_at = [&](const Spot& spot, float facing) {
        const auto found = std::find_if(people.begin(), people.end(), [&](const FighterSpec& f) { return f.name == spot.name; });
        if (found == people.end()) throw std::runtime_error("в fighters.toml нет бойца " + std::string(spot.name));
        FighterSpec fighter = *found;
        fighter.pose.position = on_ground(spot.place);
        fighter.pose.facing_rad = facing;
        return fighter;
    };
    for (std::size_t i = 0; i < wish.ours; ++i) {
        FighterSpec fighter = fighter_at(our_spots[i], north);
        fighter.side = Side::Ours;
        if (!veterans.empty() && !bring_back(fighter, veterans)) continue;
        fighter.order = {OrderKind::Hold, fighter.pose.position, 8.0f, RiskLimit::SparePeople};
        fighter.knowledge.familiar.push_back({fighter.pose.position, 12.0f});
        fighter.knowledge.tripwires = setup.map.tripwires;  // сами ставили
        setup.fighters.push_back(std::move(fighter));
    }
    for (std::size_t i = 0; i < wish.theirs; ++i) {
        FighterSpec fighter = fighter_at(their_spots[i], -north);
        fighter.name = "Противник " + std::to_string(i + 1);
        fighter.side = Side::Theirs;
        draw_person(fighter, RandomSource(wish.seed, 0).stream(RandomUse::People, i));
        bring_back(fighter, veterans);
        fighter.order = i < attackers ? Order{OrderKind::Take, on_ground(attack_goal), 6.0f, RiskLimit::Normal}
                                      : Order{OrderKind::Hold, fighter.pose.position, 6.0f, RiskLimit::Normal};
        setup.fighters.push_back(std::move(fighter));
    }
    introduce_squads(setup);
    form_squads(setup, on_ground);
    return setup;
}

void check(const char* who, std::uint32_t count, std::uint32_t most) {
    if (count < 1 || count > most) throw std::invalid_argument(std::string(who) + " может быть от 1 до " + std::to_string(most));
}

}  // namespace

BattleSetup make_setup(const Wish& wish, const Catalog& catalog, const std::filesystem::path& data_dir, const std::vector<FighterSpec>& veterans) {
    if (wish.place == Place::Prototype) {
        check("Наших на этой карте", wish.ours, most_ours);
        check("Противников на этой карте", wish.theirs, most_theirs);
        return prototype(wish, catalog, data_dir, veterans);
    }
    if (!veterans.empty()) throw std::invalid_argument("следующий бой теми же людьми есть только на карте прототипа");
    check("Бойцов на сторону", wish.ours, most_per_side);
    scale::BigBattle big;
    big.per_side = wish.ours;
    big.ground = wish.place == Place::Copies ? scale::Ground::Copies : scale::Ground::Open;
    big.night = wish.night;
    big.shots_per_minute = 0;  // стреляют, только если решили сами
    big.seed = wish.seed;
    return scale::make_big_battle(big, catalog, data_dir);
}

std::string title_of(const Wish& wish) {
    const bool equal = wish.place != Place::Prototype;
    const char* place = wish.place == Place::Prototype ? "Окопы и посадка" : wish.place == Place::Copies ? "Большая карта с окопами" : "Ровное поле";
    return std::string(place) + (equal && wish.night ? " ночью" : "") + ", " + std::to_string(wish.ours) + " на " +
           std::to_string(equal ? wish.ours : wish.theirs) + ", бой № " + std::to_string(wish.seed);
}

std::string file_name_of(const Wish& wish) {
    const bool equal = wish.place != Place::Prototype;
    const char* place = wish.place == Place::Prototype ? "okopy" : wish.place == Place::Copies ? "bolshaya" : "pole";
    return std::string("boj-") + place + (equal && wish.night ? "-noch" : "") + "-" + std::to_string(wish.ours) + "-na-" +
           std::to_string(equal ? wish.ours : wish.theirs) + "-" + std::to_string(wish.seed) + ".battle";
}

}  // namespace callsign::live
