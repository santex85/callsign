#include "cover_finder.hpp"

#include <algorithm>
#include <cmath>
#include <functional>
#include <limits>
#include <numbers>
#include <span>
#include <tuple>

namespace callsign::navigation {
namespace {

constexpr double place_step_m = 0.5;
constexpr float fan_step_rad = 0.26f;   // веер неточного направления проверяем через 15 градусов
constexpr float rim_rise_m = 0.2f;      // край ямы выше места хотя бы на столько
constexpr float above_ground_m = 0.05f; // смотрим чуть выше земли, чтобы взгляд не скользил по ней
constexpr float refine_m = 1.0f;        // в пределах шага выбираем место получше
constexpr double first_ring_m = 8.0;
constexpr float touch_m = 1e-3f;
constexpr float pi = std::numbers::pi_v<float>;
constexpr float across_body[] = {0.0f, -1.0f, 1.0f, -0.5f, 0.5f, -0.75f, 0.75f, -0.25f, 0.25f};
constexpr Stance stances[] = {Stance::Standing, Stance::Crouching, Stance::Prone};

double distance(Vec2 a, Vec2 b) {
    const double x = double{a.x} - b.x, y = double{a.y} - b.y;
    return std::sqrt(x * x + y * y);
}

bool has(const std::vector<Protection>& list, Protection protection) {
    return std::find(list.begin(), list.end(), protection) != list.end();
}

Vec2 side_direction(int side, int count) {
    const float angle = 2.0f * pi * static_cast<float>(side) / static_cast<float>(count);
    return {std::cos(angle), std::sin(angle)};
}

// Ближайшее из шестнадцати направлений. То же, что округлить atan2, но без него: зовём на каждое место и угрозу.
int nearest_side(float x, float y) {
    constexpr float tan_11 = 0.19891237f, tan_34 = 0.66817864f;  // границы между направлениями: 11.25 и 33.75 градуса
    const float ax = std::abs(x), ay = std::abs(y), low = std::min(ax, ay), high = std::max(ax, ay);
    int side = (low > tan_11 * high ? 1 : 0) + (low > tan_34 * high ? 1 : 0);
    if (ay > ax) side = 4 - side;
    if (x < 0.0f) side = 8 - side;
    return y < 0.0f ? (16 - side) % 16 : side;
}

// Лежит ли точка на препятствии. Запас на округление луча.
bool touches(const Obstacle& o, Vec3 p) {
    constexpr float slack_m = 2e-3f;
    return p.x >= o.min.x - slack_m && p.x <= o.max.x + slack_m && p.y >= o.min.y - slack_m && p.y <= o.max.y + slack_m &&
           p.z >= o.min.z - slack_m && p.z <= o.max.z + slack_m;
}

// Верх земли и всего, что останавливает пулю, в каждой клетке.
std::vector<float> solid_tops(const MapDesc& map, const GroundMap& cells) {
    std::vector<float> tops;
    const CellId count = cells.columns() * cells.rows();
    tops.reserve(static_cast<std::size_t>(count));
    for (CellId cell = 0; cell < count; ++cell) tops.push_back(cells.height(cell));
    for (const Obstacle& o : map.obstacles) {
        if (o.material == Material::Foliage) continue;
        const CellId first = cells.cell_at(ground(o.min)), last = cells.cell_at(ground(o.max));
        for (CellId y = first / cells.columns(); y <= last / cells.columns(); ++y) {
            for (CellId x = first % cells.columns(); x <= last % cells.columns(); ++x) {
                float& top = tops[static_cast<std::size_t>(cells.id(x, y))];
                top = std::max(top, o.max.z);
            }
        }
    }
    return tops;
}

}  // namespace

// Клетки, из которых луч длиной shield_reach_m может задеть препятствие, с запасом на размер тела.
std::vector<std::uint8_t> CoverFinder::cells_near_walls(const MapDesc& map) const {
    std::vector<std::uint8_t> near(static_cast<std::size_t>(ground_.columns() * ground_.rows()), 0);
    const float margin = numbers_.shield_reach_m + 2.0f * body_.at(Stance::Prone, false).half_length_m;
    for (const Obstacle& o : map.obstacles) {
        if (o.material == Material::Foliage) continue;
        const CellId first = ground_.cell_at({o.min.x - margin, o.min.y - margin}), last = ground_.cell_at({o.max.x + margin, o.max.y + margin});
        for (CellId y = first / ground_.columns(); y <= last / ground_.columns(); ++y) {
            for (CellId x = first % ground_.columns(); x <= last % ground_.columns(); ++x) near[static_cast<std::size_t>(ground_.id(x, y))] = 1;
        }
    }
    return near;
}

CoverFinder::CoverFinder(const MapDesc& map, const Terrain& terrain, const GroundMap& ground, const BodyShapes& body,
                         const CoverNumbers& numbers)
    : terrain_(terrain), ground_(ground), body_(body), numbers_(numbers), obstacles_(map.obstacles) {
    stride_ = std::max(1, static_cast<CellId>(std::lround(place_step_m / ground.cell_m())));
    lattice_columns_ = (ground.columns() + stride_ - 1) / stride_;
    const CellId lattice_rows = (ground.rows() + stride_ - 1) / stride_;
    place_at_.assign(static_cast<std::size_t>(lattice_columns_ * lattice_rows), -1);

    tops_ = solid_tops(map, ground);
    const std::vector<std::uint8_t> near_walls = cells_near_walls(map);
    const float lowest = body.at(Stance::Prone, false).top_m;
    // Самое высокое в каждом квадрате со стороной shield_reach_m: на ровном месте преград искать незачем.
    const CellId block = std::max(1, static_cast<CellId>(std::ceil(numbers.shield_reach_m / ground.cell_m())) + 1);
    const CellId block_columns = ground.columns() / block + 1, block_rows = ground.rows() / block + 1;
    std::vector<float> block_top(static_cast<std::size_t>(block_columns * block_rows), -std::numeric_limits<float>::infinity());
    for (std::size_t cell = 0; cell < tops_.size(); ++cell) {
        const auto id = static_cast<CellId>(cell);
        float& top = block_top[static_cast<std::size_t>(id / ground.columns() / block * block_columns + id % ground.columns() / block)];
        top = std::max(top, tops_[cell]);
    }
    const auto highest_near = [&](CellId x, CellId y) {
        float top = -std::numeric_limits<float>::infinity();
        for (CellId by = std::max(y / block - 1, 0); by <= std::min(y / block + 1, block_rows - 1); ++by) {
            for (CellId bx = std::max(x / block - 1, 0); bx <= std::min(x / block + 1, block_columns - 1); ++bx) {
                top = std::max(top, block_top[static_cast<std::size_t>(by * block_columns + bx)]);
            }
        }
        return top;
    };
    for (CellId y = 0; y < ground.rows(); y += stride_) {
        for (CellId x = 0; x < ground.columns(); x += stride_) {
            Place place;
            place.cell = ground.id(x, y);
            if (ground.component(place.cell) < 0) continue;
            // Перекрытие всегда выше пола, поэтому под крышей эта прикидка тоже не промахнётся.
            if (highest_near(x, y) - ground.height(place.cell) < lowest) continue;
            const Vec2 center = ground.stand(place.cell);
            const float floor = ground.height(place.cell);
            for (int side = 0; side < sides; ++side) {
                const Vec2 way = side_direction(side, sides);
                float& best = place.shield_m[static_cast<std::size_t>(side)];
                for (double d = ground.cell_m(); d <= numbers.shield_reach_m; d += ground.cell_m()) {
                    const Vec2 p{center.x + way.x * static_cast<float>(d), center.y + way.y * static_cast<float>(d)};
                    if (!terrain.contains(p)) break;
                    best = std::max(best, tops_[static_cast<std::size_t>(ground.cell_at(p))] - floor);
                }
            }
            place.walls_near = near_walls[static_cast<std::size_t>(place.cell)] != 0;
            place.pit_m = pit_at(center);
            place.roof = terrain.has_overhead_cover({center.x, center.y, floor});
            const float shield = *std::max_element(place.shield_m.begin(), place.shield_m.end());
            if (shield < lowest && place.pit_m < lowest && !place.roof) continue;
            place_at_[static_cast<std::size_t>(y / stride_ * lattice_columns_ + x / stride_)] = static_cast<std::int32_t>(places_.size());
            places_.push_back(place);
        }
    }
}

float CoverFinder::pit_at(Vec2 p) const {
    const float floor = ground_.height(p);
    std::array<float, sides> walls{};
    for (int side = 0; side < sides; ++side) {
        const Vec2 way = side_direction(side, sides);
        for (double d = ground_.cell_m(); d <= numbers_.shield_reach_m; d += ground_.cell_m()) {
            const Vec2 at{p.x + way.x * static_cast<float>(d), p.y + way.y * static_cast<float>(d)};
            if (!terrain_.contains(at)) break;
            float& wall = walls[static_cast<std::size_t>(side)];
            wall = std::max(wall, ground_.height(at) - floor);
        }
    }
    std::sort(walls.begin(), walls.end(), std::greater<>());
    const auto needed = static_cast<int>(std::ceil(numbers_.trench_sides * static_cast<float>(sides) - touch_m));
    return walls[static_cast<std::size_t>(std::clamp(needed, 1, sides) - 1)];
}

CoverFinder::Dangers CoverFinder::read_threats(const CoverQuery& query) const {
    const float muzzle = body_.at(Stance::Standing, true).muzzle_m;
    std::vector<Danger> dangers;
    for (std::uint32_t index = 0; index < query.threats.size(); ++index) {
        const Threat& threat = query.threats[index];
        Danger danger;
        danger.index = index;
        danger.by_parapet = has(threat.saved_by, Protection::Parapet);
        danger.by_trench = has(threat.saved_by, Protection::Trench);
        danger.by_overhead = has(threat.saved_by, Protection::Overhead);
        danger.by_concealment = has(threat.saved_by, Protection::Concealment);
        danger.can_answer = threat.can_respond != CanRespond::No;
        if (!danger.directed() && !danger.by_trench && !danger.by_overhead) continue;  // растяжка: прятаться бесполезно

        const float length_m = length(threat.direction);
        const bool has_source = threat.source && is_finite(*threat.source);
        const bool has_direction = std::isfinite(length_m) && length_m > 0.0f;
        if (!has_source && !has_direction && !danger.directed()) {
            dangers.push_back(std::move(danger));
            continue;
        }
        Vec3 offset{numbers_.assumed_range_m, 0.0f, 0.0f};
        if (has_source) offset = *threat.source - query.from;
        else if (has_direction) offset = threat.direction * (numbers_.assumed_range_m / length_m);
        float error = std::isfinite(threat.direction_error_rad) ? std::clamp(threat.direction_error_rad, 0.0f, pi) : pi;
        if (!has_source && !has_direction) error = pi;

        danger.above = offset.z > std::sqrt(offset.x * offset.x + offset.y * offset.y);
        if (danger.above && danger.by_parapet && !danger.by_trench && !danger.by_overhead && !danger.by_concealment) continue;
        if (danger.above) {
            danger.from.push_back(query.from + offset);
            dangers.push_back(std::move(danger));
            continue;
        }
        const int steps = static_cast<int>(std::ceil(error / fan_step_rad));
        const auto add = [&](float turn) {
            const float c = std::cos(turn), s = std::sin(turn);
            Vec3 place{query.from.x + offset.x * c - offset.y * s, query.from.y + offset.x * s + offset.y * c, query.from.z + offset.z};
            // Стрелок мог подняться в рост: про его позу боец только гадает.
            place.z = std::max(place.z, ground_.height(ground(place)) + muzzle);
            danger.from.push_back(place);
        };
        add(0.0f);
        // Сначала края веера: там укрытие кончается чаще всего.
        for (int i = steps; i > 0; --i) {
            const float turn = error * static_cast<float>(i) / static_cast<float>(steps);
            add(turn);
            add(-turn);
        }
        dangers.push_back(std::move(danger));
    }
    const std::size_t count = std::max<std::size_t>(dangers.size(), 1);
    return {std::move(dangers), query.include_partial ? 1 : count};
}

// Есть ли рядом преграда нужной высоты сразу перед серединой тела и перед обоими боками. Тоже без лучей:
// идём по клеткам к угрозе. Отсеивает одинокие тонкие стволы.
bool CoverFinder::wide_shield(const Place& place, Vec3 source) const {
    const Vec2 center = ground_.stand(place.cell);
    const BodyShape& shape = body_.at(Stance::Prone, false);
    const float x = source.x - center.x, y = source.y - center.y, range = std::sqrt(x * x + y * y);
    if (range <= touch_m) return true;
    const Vec2 ahead{x / range, y / range};
    const float low = ground_.height(place.cell) + shape.top_m - touch_m;
    const float climb = std::max(source.z - low, 0.0f) / range;
    const float step = 0.5f * static_cast<float>(ground_.cell_m());
    for (const float across : {-shape.half_width_m, shape.half_width_m, 0.0f}) {
        const Vec2 start{center.x - ahead.y * across, center.y + ahead.x * across};
        bool closed = false;
        for (float d = 0.0f; d <= numbers_.shield_reach_m + step && !closed; d += step) {
            closed = tops_[static_cast<std::size_t>(ground_.cell_at({start.x + ahead.x * d, start.y + ahead.y * d}))] >= low + climb * (d - step);
        }
        if (!closed) return false;
    }
    return true;
}

bool CoverFinder::wide_shield(const Place& place, std::span<const Danger> dangers) const {
    return std::all_of(dangers.begin(), dangers.end(), [&](const Danger& danger) {
        return !danger.directed() || std::all_of(danger.from.begin(), danger.from.end(), [&](const Vec3& source) { return wide_shield(place, source); });
    });
}

// До какого роста рядом есть преграда от всех этих угроз сразу. Ноль: хотя бы от одной нет.
float CoverFinder::shield_from(const Place& place, std::span<const Danger> dangers) const {
    const float lowest = body_.at(Stance::Prone, false).top_m - touch_m;
    const Vec2 center = ground_.stand(place.cell);
    const float floor = ground_.height(place.cell);
    float shield = std::numeric_limits<float>::infinity();
    for (const Danger& danger : dangers) {
        if (!danger.directed()) continue;
        for (const Vec3& source : danger.from) {
            const int side = nearest_side(source.x - center.x, source.y - center.y) + sides;
            float best = 0.0f;
            for (const int near : {side - 1, side, side + 1}) best = std::max(best, place.shield_m[static_cast<std::size_t>(near % sides)]);
            if (best < lowest) return 0.0f;
            // Враг ниже: луч идёт вниз, и невысокая преграда закрывает больше своей высоты.
            if (source.z > floor + best) shield = std::min(shield, best);
        }
    }
    return shield;
}

// Быстрая прикидка без лучей. Может обещать лишнее, проверят лучи.
CoverFinder::Promise CoverFinder::promise(const Place& place, const Dangers& dangers, Width width) const {
    const float lowest = body_.at(Stance::Prone, false).top_m - touch_m;
    Promise result;
    for (std::size_t g = 0; g < dangers.groups(); ++g) {
        const auto group = dangers.group(g);
        float shield = shield_from(place, group);
        if (shield > 0.0f && width == Width::Check && !wide_shield(place, group)) shield = 0.0f;
        if (shield > 0.0f) result.shielded |= only(g);
        // Если угрозы порознь, та, от которой заслон не нужен, роста не обещает.
        if (!dangers.apart() || group.front().directed()) result.shield_m = std::max(result.shield_m, shield);
        for (std::size_t i = 0; i < group.size(); ++i) {
            const Danger& danger = group[i];
            const bool unshielded = (danger.by_trench && place.pit_m >= lowest) || (danger.by_overhead && place.roof) ||
                                    (danger.above && danger.by_concealment && place.roof);
            if (!unshielded && !(danger.directed() && shield > 0.0f)) continue;
            ++result.saves;
            result.saved |= only(g * dangers.group_size + i);
        }
    }
    return result;
}

// Уходит ли луч в землю рядом с точкой. Чаще всего это бруствер или стенка окопа, и хватает высот клеток,
// без настоящего луча. guess: на каком шаге упёрся прошлый луч, у соседнего это обычно там же.
bool CoverFinder::hits_near_ground(Vec3 point, Vec3 step, int steps, int& guess) const {
    const auto inside = [&](int i) {
        const Vec3 p = point + step * static_cast<float>(i);
        return p.z < ground_.height(ground(p)) - touch_m;
    };
    if (guess <= steps && inside(guess)) return true;
    for (int i = 0; i <= steps; ++i) {
        if (inside(i)) {
            guess = i;
            return true;
        }
    }
    return false;
}

bool CoverFinder::shielded_by_ground(Vec3 point, Vec3 source, int& guess) const {
    const Vec3 way = source - point;
    const float range = length(way);
    const float reach = near_reach(range);
    if (reach <= 0.0f) return false;
    const float step_m = 0.5f * static_cast<float>(ground_.cell_m());
    return hits_near_ground(point, way * (step_m / range), static_cast<int>(reach / step_m), guess);
}

// Преграда у самого врага не в счёт: где он точно, боец не знает.
bool CoverFinder::shielded(Vec3 point, Vec3 source, RayKind ray, Shields shields, int& guess) const {
    if (shielded_by_ground(point, source, guess)) return true;
    const Vec3 way = source - point;
    const float range = length(way);
    const float far = shields == Shields::Near ? near_reach(range) : range - numbers_.shield_reach_m;
    if (shields == Shields::Ground || far <= 0.0f) return false;
    return !terrain_.visibility({point, point + way * (far / range), ray}).visible;
}

// Закрыто ли всё тело от всех направленных угроз. Тело повёрнуто к угрозе, лежащий вытянут вдоль взгляда.
bool CoverFinder::hidden(Vec3 p, const BodyShape& shape, std::span<const Danger> dangers, RayKind ray, Shields shields) const {
    int guess = 0;
    for (const float height : {1.0f, 0.5f, 0.05f}) {  // сначала макушка: её видно чаще
        for (const Danger& danger : dangers) {
            if (!danger.directed()) continue;
            for (const Vec3& source : danger.from) {
                const Vec2 way{source.x - p.x, source.y - p.y};
                const float range = std::sqrt(way.x * way.x + way.y * way.y);
                const Vec2 ahead = range > touch_m ? Vec2{way.x / range, way.y / range} : Vec2{1.0f, 0.0f};
                // Поперёк точки через каждые 6 см: между двумя стволами остаётся щель. Земле хватает 12 см, клетка крупнее. Вдоль лежащего до пяти:
                // в воронке он может торчать серединой, когда голова и ноги уже ниже края.
                const float step = shape.half_length_m > 2.0f * shape.half_width_m && height == 1.0f ? 0.5f : 2.0f;
                for (float along = -1.0f; along <= 1.0f; along += step) {
                    for (const float across : std::span(across_body).first(shields == Shields::Ground ? 5 : 9)) {
                        const float u = along * shape.half_length_m, v = across * shape.half_width_m;
                        const Vec3 point{p.x + ahead.x * u - ahead.y * v, p.y + ahead.y * u + ahead.x * v, p.z + shape.top_m * height};
                        if (!shielded(point, source, ray, shields, guess)) return false;
                    }
                }
            }
        }
        // Луч из точки ниже на той же прямой тоже уйдёт в эту землю.
        if (shields == Shields::Ground) return true;
    }
    return true;
}

// Лучшая поза в этом месте. Пусто: место ни от чего не спасает.
std::optional<CoverFinder::Shelter> CoverFinder::shelter_at(Vec3 p, float pit_m, bool roof, const Dangers& dangers, Shields shields,
                                                            const Promise& promise, Awareness& aware) const {
    const auto any = [](std::span<const Danger> group, auto&& is) { return std::any_of(group.begin(), group.end(), is); };
    // Про листву прикидка не знает, тогда надеемся на всё.
    const std::size_t hope = any(dangers.all, [](const Danger& d) { return d.by_concealment; }) ? dangers.all.size() : promise.saves;
    std::optional<Shelter> best;
    for (const Stance stance : stances) {
        const BodyShape& shape = body_.at(stance, false);
        Shelter shelter;
        shelter.stance = stance;
        shelter.overhead = roof;
        shelter.trench = pit_m >= shape.top_m - touch_m;
        const bool low_enough = shape.top_m <= promise.shield_m + touch_m;
        for (std::size_t g = 0; g < dangers.groups(); ++g) {
            const auto group = dangers.group(g);
            const bool directed = any(group, [](const Danger& d) { return d.directed(); });
            const bool conceals = any(group, [](const Danger& d) { return d.by_concealment; });
            const bool sky = any(group, [](const Danger& d) { return d.above && d.by_concealment; });
            // Сначала быстрая проверка, закрыт ли он на самом деле, потом знает ли он, чем закрыт.
            const auto covered = [&](RayKind ray, Shields by) {
                return hidden(p, shape, group, ray, by) && knows_shield(p, shape, group, ray, by, aware);
            };
            const bool parapet = directed && low_enough && (promise.shielded & only(g)) != 0 && covered(RayKind::Bullet, shields);
            // Листва в walls_near не входит, поэтому взгляд проверяем настоящим лучом.
            const Shields seen_through = shields == Shields::Ground ? Shields::Near : shields;
            const bool unseen = parapet || (conceals && (!directed || covered(RayKind::Sight, seen_through)));
            const bool concealment = unseen && (!sky || roof);
            shelter.parapet = shelter.parapet || parapet;
            shelter.concealment = shelter.concealment || concealment;
            for (std::size_t i = 0; i < group.size(); ++i) {
                const Danger& danger = group[i];
                const bool saved = (danger.by_parapet && !danger.above && parapet) || (danger.by_trench && shelter.trench) ||
                                   (danger.by_overhead && shelter.overhead) || (danger.by_concealment && concealment);
                if (!saved) continue;
                ++shelter.saves;
                shelter.saved |= only(g * dangers.group_size + i);
                shelter.saves_from.push_back(danger.index);
            }
        }
        if (shelter.saves > (best ? best->saves : 0)) best = std::move(shelter);
        if (best && best->saves >= hope) break;  // ниже лучше уже не станет
    }
    if (!best) return std::nullopt;
    best->can_return_fire = can_return_fire(p, best->stance, dangers.all);
    return best;
}

bool CoverFinder::can_return_fire(Vec3 p, Stance stance, std::span<const Danger> dangers) const {
    const Vec3 muzzle = p + Vec3{0.0f, 0.0f, body_.at(stance, true).muzzle_m};
    int guess = 0;
    return std::any_of(dangers.begin(), dangers.end(), [&](const Danger& danger) {
        return danger.can_answer && !danger.from.empty() && !shielded_by_ground(muzzle, danger.from.front(), guess) &&
               terrain_.visibility({muzzle, danger.from.front(), RayKind::Bullet}).visible;
    });
}

// Самая высокая поза, в которой место ещё может укрыть.
Stance CoverFinder::highest_stance(const Place& place, const Promise& promise) const {
    for (const Stance stance : stances) {
        const float top = body_.at(stance, false).top_m - touch_m;
        if (top <= promise.shield_m || top <= place.pit_m || place.roof) return stance;
    }
    return Stance::Prone;
}

// Отстреливаться можно хотя бы в одной из поз, в которых место может укрыть.
bool CoverFinder::may_return_fire(const Place& place, Stance highest, std::span<const Danger> dangers) const {
    const Vec3 p = on_ground(ground_.stand(place.cell));
    return std::any_of(std::begin(stances), std::end(stances),
                       [&](Stance stance) { return stance >= highest && can_return_fire(p, stance, dangers); });
}

bool CoverFinder::familiar(Vec2 p, const CoverQuery& query) {
    return std::any_of(query.familiar.begin(), query.familiar.end(),
                       [&](const FamiliarArea& area) { return distance(ground(area.center), p) <= area.radius_m; });
}

// Видит ли боец преграду в точке at: саму эту точку, верх над ней или ту же преграду по дороге взгляда к ним.
// obstacle пуст: преграда это земля. Насыпь и окоп боец узнаёт по ближнему к нему боку: дальний бруствер за ближним не виден.
bool CoverFinder::sees_shield(Vec3 at, const Obstacle* obstacle, Vec3 eye) const {
    const float top = obstacle ? obstacle->max.z : ground_.height(ground(at));
    for (const float z : {at.z, top + above_ground_m}) {
        const VisibilityAnswer look = terrain_.visibility({eye, {at.x, at.y, z}, RayKind::Sight});
        if (look.visible) return true;
        if (obstacle ? touches(*obstacle, look.blocked_at)
                     : look.blocker == Blocker::Ground && distance(ground(look.blocked_at), ground(at)) <= numbers_.shield_reach_m) {
            return true;
        }
    }
    return false;
}

// Закрывает ли тело то, о чём боец знает. Преграду, которой он не видит, пропускаем, будто её нет, и ищем за ней дальше:
// иначе он узнал бы о ней из ответа.
bool CoverFinder::knows_shield(Vec3 p, const BodyShape& shape, std::span<const Danger> dangers, RayKind ray, Shields shields,
                               Awareness& aware) const {
    const bool place_is_familiar = familiar(ground(p), aware.query);
    // В знакомом месте знакомо и то, что рядом с ним.
    if (place_is_familiar && shields != Shields::Any) return true;
    const auto known = [&](Vec3 at, const Obstacle* obstacle) {
        if ((place_is_familiar && distance(ground(at), ground(p)) <= numbers_.shield_reach_m) || familiar(ground(at), aware.query)) return true;
        const CellId cell = ground_.cell_at(ground(at));
        for (const Awareness::Shield& shield : aware.shields) {
            if (shield.cell == cell && shield.obstacle == obstacle) return shield.seen;
        }
        aware.shields.push_back({cell, obstacle, sees_shield(at, obstacle, aware.query.eye)});
        return aware.shields.back().seen;
    };
    int guess = 0;
    const auto closed = [&](Vec3 point, Vec3 source) {
        const Vec3 way = source - point;
        const float range = length(way);
        const float reach = shields == Shields::Any ? range - numbers_.shield_reach_m : near_reach(range);
        if (reach <= 0.0f) return false;
        // Чаще всего тело закрывает земля рядом, и луч не нужен.
        const float step_m = 0.5f * static_cast<float>(ground_.cell_m());
        if (shielded_by_ground(point, source, guess) && known(point + way * (static_cast<float>(guess) * step_m / range), nullptr)) return true;
        const Vec3 end = point + way * (reach / range);
        const Vec3 inside = way * (0.02f / range), onward = way * (static_cast<float>(ground_.cell_m()) / range);
        for (float gone = 0.0f; gone < reach;) {
            const VisibilityAnswer hit = terrain_.visibility({point + way * (gone / range), end, ray});
            if (hit.visible) return false;
            if (hit.blocker == Blocker::Ground) {
                if (known(hit.blocked_at + inside, nullptr)) return true;
            } else {
                for (const Obstacle& o : obstacles_) {
                    // Ствол стоит внутри листвы. Пулю держит он, и то, что листва видна, о нём не говорит.
                    if (ray == RayKind::Bullet && o.material == Material::Foliage) continue;
                    if (touches(o, hit.blocked_at) && known(hit.blocked_at, &o)) return true;
                }
            }
            gone = length(hit.blocked_at + onward - point);
        }
        return false;
    };
    const auto long_body = shape.half_length_m > 2.0f * shape.half_width_m;
    for (const Danger& danger : dangers) {
        if (!danger.directed()) continue;
        for (const Vec3& source : danger.from) {
            const float x = source.x - p.x, y = source.y - p.y, range = std::sqrt(x * x + y * y);
            const Vec2 ahead = range > touch_m ? Vec2{x / range, y / range} : Vec2{1.0f, 0.0f};
            for (const float height : {1.0f, 0.5f, 0.05f}) {
                for (const float along : {0.0f, -1.0f, 1.0f}) {
                    if (!long_body && along != 0.0f) continue;
                    for (const float across : {0.0f, -1.0f, 1.0f}) {
                        const float u = along * shape.half_length_m, v = across * shape.half_width_m;
                        if (!closed({p.x + ahead.x * u - ahead.y * v, p.y + ahead.y * u + ahead.x * v, p.z + shape.top_m * height}, source)) return false;
                    }
                }
                if (shields == Shields::Ground) break;  // ниже на той же прямой та же земля
            }
        }
    }
    return true;
}

// Знает ли боец, что над местом есть перекрытие.
bool CoverFinder::knows_roof(Vec3 p, const CoverQuery& query) const {
    if (familiar(ground(p), query)) return true;
    return std::any_of(obstacles_.begin(), obstacles_.end(), [&](const Obstacle& o) {
        return o.material != Material::Foliage && p.x >= o.min.x && p.x < o.max.x && p.y >= o.min.y && p.y < o.max.y && o.min.z >= p.z - touch_m &&
               sees_shield({p.x, p.y, o.min.z}, &o, query.eye);
    });
}

// Знает ли боец про это место. Иначе о нём нельзя даже упоминать.
bool CoverFinder::knows(Vec3 p, const CoverQuery& query) const {
    if (familiar(ground(p), query)) return true;
    const auto seen = [&](Vec3 point) {
        return terrain_.visibility({query.eye, point + Vec3{0.0f, 0.0f, above_ground_m}, RayKind::Sight}).visible;
    };
    if (seen(p)) return true;
    // Дна окопа с поля не видно, но виден его край. Только земля и только не выше глаз:
    // что за стеной или за насыпью, боец не знает.
    for (int side = 0; side < 8; ++side) {
        const Vec2 way = side_direction(side, 8);
        Vec3 rim = p;
        for (double d = ground_.cell_m(); d <= numbers_.edge_m; d += ground_.cell_m()) {
            const Vec2 at{p.x + way.x * static_cast<float>(d), p.y + way.y * static_cast<float>(d)};
            if (!terrain_.contains(at)) break;
            if (ground_.height(at) > rim.z) rim = on_ground(at);
        }
        if (rim.z >= p.z + rim_rise_m && rim.z <= query.eye.z && seen(rim)) return true;
    }
    return false;
}

CoverFinder::Merit CoverFinder::merit(const Shelter& shelter) {
    return {shelter.saves, shelter.can_return_fire, -static_cast<int>(shelter.stance)};
}

CoverSpot CoverFinder::describe(Vec3 p, const Shelter& shelter) {
    CoverSpot spot;
    spot.position = p;
    spot.stance = shelter.stance;
    if (shelter.parapet) spot.gives.push_back(Protection::Parapet);
    if (shelter.trench) spot.gives.push_back(Protection::Trench);
    if (shelter.overhead) spot.gives.push_back(Protection::Overhead);
    if (shelter.concealment) spot.gives.push_back(Protection::Concealment);
    spot.can_return_fire = shelter.can_return_fire;
    spot.saves_from = shelter.saves_from;
    return spot;
}

template <class Visit>
void CoverFinder::for_each_place(Vec2 center, double radius_m, Visit&& visit) const {
    const auto cell_of = [&](double x, double y) { return ground_.cell_at({static_cast<float>(x), static_cast<float>(y)}); };
    const CellId first = cell_of(center.x - radius_m, center.y - radius_m), last = cell_of(center.x + radius_m, center.y + radius_m);
    const CellId columns = ground_.columns();
    for (CellId y = first / columns / stride_; y <= last / columns / stride_; ++y) {
        for (CellId x = first % columns / stride_; x <= last % columns / stride_; ++x) {
            const std::int32_t index = place_at_[static_cast<std::size_t>(y * lattice_columns_ + x)];
            if (index < 0) continue;
            const Place& place = places_[static_cast<std::size_t>(index)];
            const double away = distance(center, ground_.stand(place.cell));
            if (away <= radius_m) visit(place, away);
        }
    }
}

std::vector<CoverSpot> CoverFinder::find(const CoverQuery& query) const {
    const Vec2 from = ground(query.from);
    if (query.max_count == 0 || !is_finite(query.from) || !is_finite(query.eye) || !terrain_.contains(from)) return {};
    const Dangers dangers = read_threats(query);
    if (dangers.all.empty()) return {};

    Awareness aware{query, {}};
    std::vector<Found> found;
    const Promise anything{dangers.all.size(), every_danger, every_danger, std::numeric_limits<float>::infinity()};
    if (const auto here = shelter_at(on_ground(from), pit_at(from), terrain_.has_overhead_cover(on_ground(from)), dangers, Shields::Any,
                                     anything, aware)) {
        CoverSpot spot = describe(on_ground(from), *here);
        spot.is_current = true;
        found.push_back({std::move(spot), here->saves, merit(*here), here->saved});
    }

    struct Candidate {
        double away = 0.0;
        const Place* place = nullptr;
        Promise promise;
        std::optional<bool> may_fire;
        bool checked = false;
        std::optional<Shelter> shelter;  // пусто после проверки: не укрывает или боец о нём не знает
    };
    const double map_size = ground_.cell_m() * (ground_.columns() + ground_.rows());
    const double max_distance_m = query.max_distance_m > 0.0f ? std::min<double>(query.max_distance_m, map_size) : 0.0;
    RouteSearch routes(ground_, from, numbers_.climb_cost, max_distance_m);
    std::vector<Candidate> candidates;  // от ближних к дальним
    std::vector<std::int32_t> candidate_of(places_.size(), -1);
    // Округу берём кругами: обычно укрытие рядом, и дальние места смотреть не приходится.
    double gathered_m = -1.0;
    const auto gather_more = [&] {
        if (gathered_m >= max_distance_m) return false;
        const double inner = gathered_m;
        gathered_m = inner < 0.0 ? std::min(first_ring_m, max_distance_m) : std::min(2.0 * inner, max_distance_m);
        const auto old = static_cast<std::ptrdiff_t>(candidates.size());
        for_each_place(from, gathered_m, [&](const Place& place, double away) {
            if (away <= inner || !routes.connected(place.cell)) return;
            if (const Promise hope = promise(place, dangers, Width::Guess); hope.saves > 0) candidates.push_back({away, &place, hope});
        });
        std::sort(candidates.begin() + old, candidates.end(), [](const Candidate& a, const Candidate& b) {
            return std::tuple(a.away, a.place->cell) < std::tuple(b.away, b.place->cell);
        });
        for (auto i = static_cast<std::size_t>(old); i < candidates.size(); ++i) {
            candidate_of[static_cast<std::size_t>(candidates[i].place - places_.data())] = static_cast<std::int32_t>(i);
        }
        return true;
    };
    const auto check = [&](Candidate& candidate) -> const std::optional<Shelter>& {
        if (!candidate.checked) {
            candidate.checked = true;
            const Vec3 p = on_ground(ground_.stand(candidate.place->cell));
            // Знает ли боец о месте, спрашиваем до проверки тела: это несколько лучей вместо сотен.
            if (candidate.promise.shield_m > 0.0f) candidate.promise = promise(*candidate.place, dangers, Width::Check);
            if (candidate.promise.saves == 0) return candidate.shelter;
            if (!knows(p, query)) return candidate.shelter;
            const bool roof = candidate.place->roof && knows_roof(p, query);
            candidate.shelter = shelter_at(p, candidate.place->pit_m, roof, dangers,
                                           candidate.place->walls_near ? Shields::Near : Shields::Ground, candidate.promise, aware);
        }
        return candidate.shelter;
    };
    // Годится ли лучшее, чем это место может оказаться. Стрельбу проверяем, только когда от неё зависит ответ.
    const bool concealment_helps = std::any_of(dangers.all.begin(), dangers.all.end(), [](const Danger& d) { return d.by_concealment; });
    const auto may_be = [&](Candidate& candidate, auto&& good) {
        // Листву прикидка не видит, а от взгляда она закрывает и выше преграды: тогда обещаем всё.
        const Stance highest = concealment_helps ? Stance::Standing : highest_stance(*candidate.place, candidate.promise);
        const std::size_t saves = concealment_helps ? dangers.all.size() : candidate.promise.saves;
        const auto hope = [&](bool fire) { return Merit{saves, fire, -static_cast<int>(highest)}; };
        if (!good(hope(true))) return false;
        if (good(hope(false))) return true;
        if (!candidate.may_fire) candidate.may_fire = may_return_fire(*candidate.place, highest, dangers.all);
        return *candidate.may_fire;
    };
    // needed: от скольких угроз место должно спасать в этом проходе. enough: сколько ближних таких мест хватит.
    const auto search = [&](std::size_t needed, std::size_t enough) {
        for (std::size_t next = 0;; ++next) {
            // Сравнивать будем с соседями в пределах refine_m, поэтому они уже должны быть в списке.
            while ((next >= candidates.size() || candidates[next].away > gathered_m - refine_m) && gather_more()) {}
            if (next >= candidates.size()) return;
            Candidate& candidate = candidates[next];
            if (candidate.promise.saves < needed) continue;
            const Vec2 center = ground_.stand(candidate.place->cell);
            // Рядом уже есть место не хуже. Лучшее место рядом с худшим оставляем: лёжа у окопа боец должен узнать про окоп.
            // Если угрозы порознь, место от другой угрозы тоже нужно: за камнем с той стороны и с этой.
            const auto crowded = [&](Vec2 p, const Merit& value, DangerSet saved) {
                return std::any_of(found.begin(), found.end(), [&](const Found& f) {
                    return distance(ground(f.spot.position), p) < numbers_.spot_spacing_m && f.merit >= value && (!dangers.apart() || (saved & ~f.saved) == 0);
                });
            };
            // Путь не короче прямой, поэтому дальше ничего ближе уже не найдётся.
            const auto closer = std::count_if(found.begin(), found.end(), [&](const Found& f) {
                return f.saves >= needed && f.spot.path_length_m <= candidate.away;
            });
            if (static_cast<std::size_t>(closer) >= enough) return;
            const DangerSet hope = concealment_helps ? every_danger : candidate.promise.saved;
            if (crowded(center, {dangers.all.size(), true, 0}, hope)) continue;  // лучше уже не бывает
            if (!candidate.checked && !may_be(candidate, [&](const Merit& m) { return !crowded(center, m, hope); })) continue;
            auto best = check(candidate);
            if (!best || candidate.promise.saves < needed || best->saves < needed || crowded(center, merit(*best), best->saved)) continue;
            const Place* best_place = candidate.place;
            for_each_place(center, std::min(refine_m, 0.5f * numbers_.spot_spacing_m), [&](const Place& place, double) {
                const std::int32_t index = candidate_of[static_cast<std::size_t>(&place - places_.data())];
                if (index < 0 || place.roof != candidate.place->roof) return;
                Candidate& neighbour = candidates[static_cast<std::size_t>(index)];
                if (!neighbour.checked && !may_be(neighbour, [&](const Merit& m) { return m > merit(*best); })) return;
                const auto& other = check(neighbour);
                if (other && merit(*other) > merit(*best) && !crowded(ground_.stand(place.cell), merit(*other), other->saved)) {
                    best = other;
                    best_place = &place;
                }
            });
            const Vec2 chosen = ground_.stand(best_place->cell);
            const auto length_m = routes.length_to(chosen);
            if (!length_m) continue;
            CoverSpot spot = describe(on_ground(chosen), *best);
            spot.path_length_m = static_cast<float>(*length_m);
            found.push_back({std::move(spot), best->saves, merit(*best), best->saved});
        }
    };
    // Просят и неполные: половину ответа оставляем им, иначе далёкие полные места вытеснили бы окоп в двух шагах.
    search(dangers.all.size(), dangers.apart() ? (query.max_count + 1) / 2 : query.max_count);
    if (dangers.all.size() > 1 && (dangers.apart() || found.size() < query.max_count)) search(1, query.max_count);

    // Полных мест проход находит и больше, чем просили. Оставляем место под бойцом, половину ответа ближним полным,
    // остальное ближайшим любого вида.
    if (dangers.apart() && found.size() > query.max_count) {
        std::stable_sort(found.begin(), found.end(), [](const Found& a, const Found& b) {
            return std::tuple(!a.spot.is_current, a.spot.path_length_m) < std::tuple(!b.spot.is_current, b.spot.path_length_m);
        });
        std::size_t full_left = (query.max_count + 1) / 2;
        std::vector<Found> kept, rest;
        for (Found& f : found) {
            const bool full = f.saves == dangers.all.size() && full_left > 0;
            if (full) --full_left;
            (full || f.spot.is_current ? kept : rest).push_back(std::move(f));
        }
        for (Found& f : rest) {
            if (kept.size() < query.max_count) kept.push_back(std::move(f));
        }
        found = std::move(kept);
    }
    std::stable_sort(found.begin(), found.end(), [&](const Found& a, const Found& b) {
        const bool a_full = a.saves == dangers.all.size(), b_full = b.saves == dangers.all.size();
        return a_full != b_full ? a_full : a.spot.path_length_m < b.spot.path_length_m;
    });
    // Место под самим бойцом в ответе остаётся всегда.
    while (found.size() > query.max_count) {
        found.erase(found.back().spot.is_current ? found.end() - 2 : found.end() - 1);
    }
    std::vector<CoverSpot> result;
    for (Found& f : found) result.push_back(std::move(f.spot));
    return result;
}

}  // namespace callsign::navigation
