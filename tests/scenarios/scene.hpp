#pragma once

#include <functional>
#include <optional>
#include <string>
#include <vector>

#include "callsign/contracts/parts.hpp"

// Сцена: с чего начинается один прогон сценария.
// Проверяемый боец всегда номер 0. Остальные манекены: стоят, ходят и стреляют по расписанию.
namespace scenarios {

using namespace callsign;

inline constexpr FighterId kSubject{0};
inline constexpr FighterId kEnemy{1};
inline constexpr int kTicksPerSecond = 20;
inline constexpr float kOverhead = 0.3f;  // на сколько выше бойца проходит пуля манекена, метров

// Прямоугольный окоп или канава. Сценарий сам знает, где укрыто, и не спрашивает об этом проверяемый код.
struct Trench {
    float x0 = 0.0f, y0 = 0.0f, x1 = 0.0f, y1 = 0.0f;
    float floor = -1.1f;
    float lip = 0.55f;  // верх бруствера
    bool contains(Vec3 p, float margin_m = 0.3f) const;
    Vec3 middle() const { return {(x0 + x1) / 2, (y0 + y1) / 2, floor}; }
};

// Манекен не падает: попадание в него считается, но рана нулевая. Иначе удачный выстрел обрывал бы сценарий.
// Целится всегда чуть выше бойца: пуля проходит рядом, но не ранит, даже если боец успел встать, пока она летит.
struct Puppet {
    std::function<Pose(double t)> pose;
    std::function<bool(Tick tick)> fires = [](Tick) { return false; };
};

struct InjectedEvent {
    Tick tick = 0;
    EventBody body;
};

struct Arsenal {
    WeaponId rifle, rgd5, f1, mortar;
    std::string missing;  // каких имён нет в каталоге
    std::optional<FlareTypeId> flare;  // пусто: мины нет, и обстановка с ней не сложится
    float flare_height_m = 0.0f;
};
const Catalog& game_catalog();  // настоящий каталог из data/

// Размеры тела здесь всегда из настоящего каталога.
inline Vec3 eye_position(const Pose& pose) { return callsign::eye_position(game_catalog().body, pose); }
inline Vec3 muzzle_position(const Pose& pose) { return callsign::muzzle_position(game_catalog().body, pose); }
inline Vec3 top_position(const Pose& pose) { return callsign::top_position(game_catalog().body, pose); }

Arsenal find_arsenal(const Catalog& catalog);

struct Scene {
    BattleSetup setup;  // fighters[i + 1] это puppets[i]
    std::vector<Puppet> puppets;
    std::vector<InjectedEvent> injected;
    std::vector<Trench> trenches;
    Arsenal arsenal;
    double seconds = 60.0;

    void dig(const Trench& trench, bool front_parapet = true);
    void add_obstacle(Vec3 min, Vec3 max, Material material) { setup.map.obstacles.push_back({min, max, material}); }
    void add_puppet(Puppet puppet);
    FighterSpec& subject() { return setup.fighters.front(); }
    void knows(const Trench& trench);
    const Trench* trench_at(Vec3 p) const;
    // Верх тела не выше бруствера.
    bool covered(const Pose& pose) const;
    // Куда целится манекен: чуть выше бойца, но не в бруствер, за которым тот пригнулся.
    Vec3 aim_over(const Pose& pose) const;
};

// Ровная карта 100x100 м, день, один боец с автоматом.
Scene make_scene(const std::string& fighter, const Arsenal& arsenal, std::uint64_t seed);

// Восемь бойцов прототипа, их черты и опыт лежат в data/common/fighters.toml.
const std::vector<std::string>& fighter_names();
bool is_experienced(const std::string& fighter);

Pose pose_at(Vec3 position, Stance stance, bool exposed, float facing_rad);
// Свободен ли луч. Своя простая проверка по описанию карты, чтобы не зависеть от проверяемой части «земля».
bool clear_line(const MapDesc& map, Vec3 from, Vec3 to, bool sight);
// Очередь из трёх пуль каждые period_s секунд.
std::function<bool(Tick)> bursts(double from_s, double to_s, double period_s, double shift_s = 0.0);

inline constexpr float kNorth = 1.57079633f;  // к противнику
inline constexpr float kSouth = -1.57079633f;

}  // namespace scenarios
