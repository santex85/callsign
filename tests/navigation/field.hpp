#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

#include "callsign/contracts/random.hpp"
#include "callsign/data/loader.hpp"
#include "callsign/navigation/navigation.hpp"
#include "callsign/terrain/terrain.hpp"
#include "doctest/doctest.h"

// Поле для проверок пути и укрытий. Проверки внутри свои и простые: код части они не зовут.
namespace field {

using namespace callsign;

inline const BodyShapes& body() {
    static const BodyShapes shapes = make_data()->load_catalog(CALLSIGN_DATA_DIR).body;
    return shapes;
}

inline const ParameterTable& numbers() {
    static const ParameterTable table = make_data()->load_parameters(std::filesystem::path(CALLSIGN_DATA_DIR) / "navigation/numbers.toml");
    return table;
}

inline float number(const char* name) { return static_cast<float>(numbers().at(name).value); }

struct Field {
    MapDesc map;
    std::unique_ptr<Terrain> terrain;
    std::unique_ptr<Navigation> navigation;

    explicit Field(MapDesc desc) : map(std::move(desc)) {}

    void dig(Vec2 low, Vec2 high, float height) {
        for (MapTile& tile : map.tiles) {
            for (int i = 0; i < map.tile_cells * map.tile_cells; ++i) {
                const float x = (static_cast<float>(tile.x * map.tile_cells + i % map.tile_cells) + 0.5f) * map.cell_m;
                const float y = (static_cast<float>(tile.y * map.tile_cells + i / map.tile_cells) + 0.5f) * map.cell_m;
                if (x > low.x && x < high.x && y > low.y && y < high.y) tile.heights[static_cast<std::size_t>(i)] = height;
            }
        }
    }
    void put(Vec3 min, Vec3 max, Material material = Material::Concrete) { map.obstacles.push_back({min, max, material}); }
    void build() {
        terrain = make_terrain(map);
        navigation = make_navigation(map, *terrain, body(), numbers());
    }
    Vec3 at(float x, float y) const { return {x, y, terrain->height_at({x, y})}; }

    // Тело идущего задевает препятствие. У края перекрытия, которое выше пригнувшегося, голову пригибают.
    bool touches(Vec2 p, float width_m) const {
        const float floor = terrain->height_at(p), top = floor + body().at(Stance::Standing, false).top_m;
        return std::any_of(map.obstacles.begin(), map.obstacles.end(), [&](const Obstacle& o) {
            const float half_width_m = o.min.z >= floor + body().at(Stance::Crouching, false).top_m ? -0.002f : width_m;
            return o.material != Material::Foliage && p.x > o.min.x - half_width_m && p.x < o.max.x + half_width_m &&
                   p.y > o.min.y - half_width_m && p.y < o.max.y + half_width_m && o.max.z > floor + 0.001f && o.min.z < top - 0.001f;
        });
    }

    // Идёт по ломаной шагами по сантиметру. Возвращает длину пути или nullopt, если путь где-то непроходим.
    std::optional<float> walk(Vec3 from, const std::vector<Vec3>& path) const {
        const float width = body().at(Stance::Standing, false).half_width_m - 0.002f;
        float total = 0.0f;
        Vec2 a = ground(from);
        for (const Vec3& next : path) {
            const Vec2 b = ground(next);
            const float leg = std::hypot(b.x - a.x, b.y - a.y);
            const int steps = std::max(1, static_cast<int>(leg / 0.01f));
            float floor = terrain->height_at(a);
            for (int i = 1; i <= steps; ++i) {
                const float share = static_cast<float>(i) / static_cast<float>(steps);
                const Vec2 p{a.x + (b.x - a.x) * share, a.y + (b.y - a.y) * share};
                const float height = terrain->height_at(p);
                if (touches(p, width) || std::abs(height - floor) > number("max_wall_m") + 0.001f) return std::nullopt;
                floor = height;
            }
            if (next.z != terrain->height_at(b)) return std::nullopt;
            total += leg;
            a = b;
        }
        return total;
    }

    // Закрыт ли боец от пули из точки source: сетка по всей коробке тела, повёрнутой к стрелку.
    // Точки не те, что внутри части. Щель между стволами уже 6 см часть может не заметить, это до десятой доли тела.
    bool safe(const CoverSpot& spot, Vec3 source) const {
        const BodyShape& shape = body().at(spot.stance, false);
        const float dx = source.x - spot.position.x, dy = source.y - spot.position.y, range = std::hypot(dx, dy);
        int open = 0;
        for (int i = -5; i <= 5; ++i) {
            for (int j = -5; j <= 5; ++j) {
                for (int k = 0; k <= 8; ++k) {
                    const float along = shape.half_length_m * static_cast<float>(i) / 5.0f;
                    const float across = shape.half_width_m * static_cast<float>(j) / 5.0f;
                    const Vec3 p{spot.position.x + (dx * along - dy * across) / range, spot.position.y + (dy * along + dx * across) / range,
                                 spot.position.z + shape.top_m * (0.02f + 0.98f * static_cast<float>(k) / 8.0f)};
                    if (terrain->visibility({source, p, RayKind::Bullet}).visible) ++open;
                }
            }
        }
        return open * 10 <= 11 * 11 * 9;
    }

    // Мог ли боец знать про место: оно знакомо, видно само или видна земля вокруг него.
    bool could_know(Vec3 place, Vec3 eye, const std::vector<FamiliarArea>& familiar) const {
        for (const FamiliarArea& area : familiar) {
            if (std::hypot(area.center.x - place.x, area.center.y - place.y) <= area.radius_m) return true;
        }
        const float reach = number("edge_m") + map.cell_m;
        // Сначала крупно, потом мелко: видимый клочок бывает уже крупного шага.
        for (const float step : {0.125f, 0.05f}) {
            for (float y = place.y - reach; y <= place.y + reach; y += step) {
                for (float x = place.x - reach; x <= place.x + reach; x += step) {
                    if (terrain->contains({x, y}) && terrain->visibility({eye, at(x, y) + Vec3{0, 0, 0.06f}, RayKind::Sight}).visible) return true;
                }
            }
        }
        return false;
    }
};

// Числа берём по одному: порядок аргументов функции в C++ не задан, и на разных компиляторах выходили бы разные места.
inline Vec3 random_place(const Field& field, Random& random, float low, float high) {
    const float x = random.between(low, high);
    const float y = random.between(low, high);
    return field.at(x, y);
}

inline Field flat() { return Field(make_flat_map(100.0f, 100.0f)); }

inline const Field& prototype() {
    static const Field field = [] {
        Field result(make_data()->load_map(std::filesystem::path(CALLSIGN_DATA_DIR) / "maps/prototype.toml"));
        result.build();
        return result;
    }();
    return field;
}

inline Threat shooter(Vec3 source) {
    Threat threat;
    threat.source = source;
    threat.direction = {1, 0, 0};
    threat.saved_by = {Protection::Parapet, Protection::Smoke};
    threat.can_respond = CanRespond::Yes;
    threat.confidence = 1.0f;
    return threat;
}

inline Threat mortar() {
    Threat threat;
    threat.saved_by = {Protection::Trench, Protection::Overhead};
    return threat;
}

// Запрос вместе с тем, на что он ссылается.
struct Ask {
    const Field& field;
    Vec3 from;
    std::vector<Threat> threats;
    std::vector<FamiliarArea> familiar = {};
    float max_distance_m = 30.0f;
    std::uint32_t max_count = 8;
    Stance stance = Stance::Standing;
    bool include_partial = false;

    Vec3 eye() const { return from + Vec3{0, 0, body().at(stance, false).eye_m}; }
    std::vector<CoverSpot> covers() const {
        return field.navigation->find_cover({from, eye(), familiar, threats, max_distance_m, max_count, include_partial});
    }
};

inline bool gives(const CoverSpot& spot, Protection protection) {
    return std::find(spot.gives.begin(), spot.gives.end(), protection) != spot.gives.end();
}

}  // namespace field
