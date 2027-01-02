// Один поиск укрытий: от запроса до ответа. Что место может и от чего спасает, считает cover_finder.cpp.
#include <algorithm>
#include <cmath>
#include <deque>
#include <limits>
#include <tuple>

#include "cover_finder.hpp"

namespace callsign::navigation {
namespace {

constexpr float refine_m = 1.0f;  // в пределах шага выбираем место получше
constexpr double first_ring_m = 8.0;

double distance(Vec2 a, Vec2 b) {
    const double x = double{a.x} - b.x, y = double{a.y} - b.y;
    return std::sqrt(x * x + y * y);
}

}  // namespace

template <class Visit>
void CoverFinder::for_each_place(Vec2 center, double radius_m, Visit&& visit) const {
    const auto cell_of = [&](double x, double y) { return ground_.cell_at({static_cast<float>(x), static_cast<float>(y)}); };
    const double reach = radius_m + ground_.cell_m();
    const CellId first = cell_of(center.x - reach, center.y - reach), last = cell_of(center.x + reach, center.y + reach);
    const CellId columns = ground_.columns();
    for (CellId y = first / columns / stride_; y <= last / columns / stride_; ++y) {
        for (CellId x = first % columns / stride_; x <= last % columns / stride_; ++x) {
            const std::int32_t index = place_at_[static_cast<std::size_t>(y * lattice_columns_ + x)];
            if (index < 0) continue;
            // Стоят не всегда в середине клетки, а где именно, зависит от того, что боец знает.
            const auto i = static_cast<std::size_t>(index);
            if (distance(center, ground_.center(places_[i].cell)) <= radius_m + ground_.cell_m()) visit(i);
        }
    }
}

// Помнит, какие места вокруг бойца уже посмотрели и что нашли.
class CoverFinder::Search {
public:
    Search(const CoverFinder& finder, const CoverQuery& query, const Dangers& dangers, Awareness& aware);
    std::vector<CoverSpot> run();

private:
    struct Candidate {
        double away = 0.0;
        std::size_t index = 0;  // в places_
        const Place* place = nullptr;
        Promise promise;
        std::optional<bool> may_fire;
        bool checked = false;
        std::optional<Shelter> shelter;  // пусто после проверки: не укрывает или боец о нём не знает
    };

    void add_current();
    bool gather_more();
    std::optional<Candidate> candidate_at(std::size_t index, double inner_m);
    const Place* place_believed(const Place& place, Vec2 center);
    const std::optional<Shelter>& check(Candidate& candidate);
    std::optional<Shelter> shelter_of(Candidate& candidate);
    template <class Good>
    bool may_be(Candidate& candidate, Good&& good);
    bool crowded(Vec2 p, const Merit& value, DangerSet saved) const;
    std::size_t nearer(double away_m, std::size_t needed) const;
    void search(std::size_t needed, std::size_t enough);
    void try_candidate(Candidate& candidate, std::size_t needed);
    const Place* better_nearby(const Candidate& candidate, Shelter& best);
    void leave_partial();
    std::vector<CoverSpot> answer();

    const CoverFinder& finder_;
    const CoverQuery& query_;
    const Dangers& dangers_;
    Awareness& aware_;
    const Vec2 from_;
    const double max_distance_m_;
    const bool concealment_helps_;
    RouteSearch routes_;
    std::vector<Candidate> candidates_;       // от ближних к дальним
    std::deque<Place> believed_;              // места, где боец встал бы иначе, чем можно на самом деле
    std::vector<std::int32_t> candidate_of_;  // по номеру места, -1: не годится или ещё не смотрели
    double gathered_m_ = -1.0;
    std::vector<Found> found_;
};

CoverFinder::Search::Search(const CoverFinder& finder, const CoverQuery& query, const Dangers& dangers, Awareness& aware)
    : finder_(finder), query_(query), dangers_(dangers), aware_(aware), from_(ground(query.from)),
      max_distance_m_(query.max_distance_m > 0.0f
                          ? std::min<double>(query.max_distance_m, finder.ground_.cell_m() * (finder.ground_.columns() + finder.ground_.rows()))
                          : 0.0),
      concealment_helps_(std::any_of(dangers.all.begin(), dangers.all.end(), [](const Danger& d) { return d.by_concealment; })),
      routes_(finder.ground_, from_, finder.numbers_.climb_cost, max_distance_m_, &aware), candidate_of_(finder.places_.size(), -1) {}

// Место под самим бойцом.
void CoverFinder::Search::add_current() {
    const Vec3 p = finder_.on_ground(from_);
    const Promise anything{dangers_.all.size(), every_danger, every_danger, std::numeric_limits<float>::infinity()};
    const auto here =
        finder_.shelter_at(p, finder_.pit_at(from_), finder_.terrain_.has_overhead_cover(p), dangers_, Shields::Any, anything, aware_);
    if (!here) return;
    CoverSpot spot = describe(p, *here);
    spot.is_current = true;
    found_.push_back({std::move(spot), here->saves, merit(*here), here->saved});
}

// Округу берём кругами: обычно укрытие рядом, и дальние места смотреть не приходится.
bool CoverFinder::Search::gather_more() {
    if (gathered_m_ >= max_distance_m_) return false;
    const double inner = gathered_m_;
    gathered_m_ = inner < 0.0 ? std::min(first_ring_m, max_distance_m_) : std::min(2.0 * inner, max_distance_m_);
    const auto old = static_cast<std::ptrdiff_t>(candidates_.size());
    finder_.for_each_place(from_, gathered_m_, [&](std::size_t index) {
        if (auto candidate = candidate_at(index, inner)) candidates_.push_back(std::move(*candidate));
    });
    std::sort(candidates_.begin() + old, candidates_.end(), [](const Candidate& a, const Candidate& b) {
        return std::tuple(a.away, a.place->cell) < std::tuple(b.away, b.place->cell);
    });
    for (auto i = static_cast<std::size_t>(old); i < candidates_.size(); ++i) {
        candidate_of_[candidates_[i].index] = static_cast<std::int32_t>(i);
    }
    return true;
}

// Может ли место в новом круге укрыть. Пока прикидка без лучей.
std::optional<CoverFinder::Search::Candidate> CoverFinder::Search::candidate_at(std::size_t index, double inner_m) {
    const Place* place = &finder_.places_[index];
    const auto guess = [&](const Place& at) { return finder_.promise(at, dangers_, Width::Guess); };
    // Сначала прикидка: она дешевле, чем узнавать, где боец встал бы. Смотрим и на место, и на середину клетки.
    Promise hope = guess(*place);
    if (hope.saves == 0 && (place->middle < 0 || guess(finder_.middles_[static_cast<std::size_t>(place->middle)]).saves == 0)) return std::nullopt;
    const Vec2 center = aware_.stand(place->cell);
    const double away = distance(from_, center);
    if (away <= inner_m || away > gathered_m_) return std::nullopt;
    if (finder_.ground_.tight(place->cell)) {
        if (!finder_.ground_.climb_along(center, center, GroundMap::Start::Clear, &aware_)) return std::nullopt;
        if (center != place->center) {
            place = place_believed(*place, center);
            if (!place) return std::nullopt;
            hope = guess(*place);
        }
    }
    if (hope.saves == 0) return std::nullopt;
    return Candidate{away, index, place, hope, {}, false, {}};
}

// То же место, но там, где боец встал бы, зная то, что знает. Пусто: укрыться там нечем.
const CoverFinder::Place* CoverFinder::Search::place_believed(const Place& place, Vec2 center) {
    if (center == finder_.ground_.center(place.cell)) {
        return place.middle < 0 ? nullptr : &finder_.middles_[static_cast<std::size_t>(place.middle)];
    }
    const auto measured = finder_.measure(place.cell, center);
    return measured ? &believed_.emplace_back(*measured) : nullptr;
}

const std::optional<CoverFinder::Shelter>& CoverFinder::Search::check(Candidate& candidate) {
    if (!candidate.checked) {
        candidate.checked = true;
        candidate.shelter = shelter_of(candidate);
    }
    return candidate.shelter;
}

// Настоящая проверка места, лучами. Заодно уточняет, что оно обещает.
std::optional<CoverFinder::Shelter> CoverFinder::Search::shelter_of(Candidate& candidate) {
    const Place& place = *candidate.place;
    const Vec3 p = finder_.on_ground(place.center);
    if (candidate.promise.shield_m > 0.0f) candidate.promise = finder_.promise(place, dangers_, Width::Check);
    if (candidate.promise.saves == 0) return std::nullopt;
    // Знает ли боец о месте, спрашиваем до проверки тела: это несколько лучей вместо сотен.
    if (!finder_.knows(p, query_, aware_)) return std::nullopt;
    // В листве укроет и там, где места бы не было, не будь рядом стенки. О ней боец должен знать.
    if (concealment_helps_) {
        const auto known = finder_.measure(place.cell, place.center, &aware_);
        if (!known) return std::nullopt;
        candidate.promise = finder_.promise(*known, dangers_, Width::Check, &aware_);
        if (candidate.promise.saves == 0) return std::nullopt;
    }
    const bool roof = place.roof && aware_.knows_roof(p);
    return finder_.shelter_at(p, place.pit_m, roof, dangers_, place.walls_near ? Shields::Near : Shields::Ground, candidate.promise, aware_);
}

// Годится ли лучшее, чем это место может оказаться. Стрельбу проверяем, только когда от неё зависит ответ.
template <class Good>
bool CoverFinder::Search::may_be(Candidate& candidate, Good&& good) {
    // Листву прикидка не видит, а от взгляда она закрывает и выше преграды: тогда обещаем всё.
    const Stance highest = concealment_helps_ ? Stance::Standing : finder_.highest_stance(*candidate.place, candidate.promise);
    const std::size_t saves = concealment_helps_ ? dangers_.all.size() : candidate.promise.saves;
    const auto hope = [&](bool fire) { return Merit{saves, fire, -static_cast<int>(highest)}; };
    if (!good(hope(true))) return false;
    if (good(hope(false))) return true;
    if (!candidate.may_fire) candidate.may_fire = finder_.may_return_fire(*candidate.place, highest, dangers_.all, aware_);
    return *candidate.may_fire;
}

// Рядом уже есть место не хуже. Лучшее место рядом с худшим оставляем: лёжа у окопа боец должен узнать про окоп.
// Если угрозы порознь, место от другой угрозы тоже нужно: за камнем с той стороны и с этой.
bool CoverFinder::Search::crowded(Vec2 p, const Merit& value, DangerSet saved) const {
    return std::any_of(found_.begin(), found_.end(), [&](const Found& f) {
        return distance(ground(f.spot.position), p) < finder_.numbers_.spot_spacing_m && f.merit >= value &&
               (!dangers_.apart() || (saved & ~f.saved) == 0);
    });
}

// Сколько уже найдено подходящих мест, до которых идти не дальше.
std::size_t CoverFinder::Search::nearer(double away_m, std::size_t needed) const {
    return static_cast<std::size_t>(std::count_if(
        found_.begin(), found_.end(), [&](const Found& f) { return f.saves >= needed && f.spot.path_length_m <= away_m; }));
}

// needed: от скольких угроз место должно спасать в этом проходе. enough: сколько ближних таких мест хватит.
void CoverFinder::Search::search(std::size_t needed, std::size_t enough) {
    for (std::size_t next = 0;; ++next) {
        // Сравнивать будем с соседями в пределах refine_m, поэтому они уже должны быть в списке.
        while ((next >= candidates_.size() || candidates_[next].away > gathered_m_ - refine_m) && gather_more()) {}
        if (next >= candidates_.size()) return;
        Candidate& candidate = candidates_[next];
        if (candidate.promise.saves < needed) continue;
        // Путь не короче прямой, поэтому дальше ничего ближе уже не найдётся.
        if (nearer(candidate.away, needed) >= enough) return;
        try_candidate(candidate, needed);
    }
}

void CoverFinder::Search::try_candidate(Candidate& candidate, std::size_t needed) {
    const Vec2 center = candidate.place->center;
    const DangerSet hope = concealment_helps_ ? every_danger : candidate.promise.saved;
    if (crowded(center, {dangers_.all.size(), true, 0}, hope)) return;  // лучше уже не бывает
    if (!candidate.checked && !may_be(candidate, [&](const Merit& m) { return !crowded(center, m, hope); })) return;
    std::optional<Shelter> best = check(candidate);
    if (!best || candidate.promise.saves < needed || best->saves < needed || crowded(center, merit(*best), best->saved)) return;
    const Vec2 chosen = better_nearby(candidate, *best)->center;
    const auto length_m = routes_.length_to(chosen);
    if (!length_m) return;
    CoverSpot spot = describe(finder_.on_ground(chosen), *best);
    spot.path_length_m = static_cast<float>(*length_m);
    found_.push_back({std::move(spot), best->saves, merit(*best), best->saved});
}

// Лучшее место в шаге от этого или оно само. Чем оно укрывает, кладёт в best.
const CoverFinder::Place* CoverFinder::Search::better_nearby(const Candidate& candidate, Shelter& best) {
    const Vec2 center = candidate.place->center;
    const Place* best_place = candidate.place;
    const double near_m = std::min(refine_m, 0.5f * finder_.numbers_.spot_spacing_m);
    finder_.for_each_place(center, near_m, [&](std::size_t place) {
        const std::int32_t index = candidate_of_[place];
        if (index < 0) return;
        Candidate& neighbour = candidates_[static_cast<std::size_t>(index)];
        if (distance(center, neighbour.place->center) > near_m || neighbour.place->roof != candidate.place->roof) return;
        if (!neighbour.checked && !may_be(neighbour, [&](const Merit& m) { return m > merit(best); })) return;
        const auto& other = check(neighbour);
        if (other && merit(*other) > merit(best) && !crowded(neighbour.place->center, merit(*other), other->saved)) {
            best = *other;
            best_place = neighbour.place;
        }
    });
    return best_place;
}

// Полных мест проход находит и больше, чем просили. Оставляем место под бойцом, половину ответа ближним полным,
// остальное ближайшим любого вида.
void CoverFinder::Search::leave_partial() {
    std::stable_sort(found_.begin(), found_.end(), [](const Found& a, const Found& b) {
        return std::tuple(!a.spot.is_current, a.spot.path_length_m) < std::tuple(!b.spot.is_current, b.spot.path_length_m);
    });
    std::size_t full_left = (query_.max_count + 1) / 2;
    std::vector<Found> kept, rest;
    for (Found& f : found_) {
        const bool full = f.saves == dangers_.all.size() && full_left > 0;
        if (full) --full_left;
        (full || f.spot.is_current ? kept : rest).push_back(std::move(f));
    }
    for (Found& f : rest) {
        if (kept.size() < query_.max_count) kept.push_back(std::move(f));
    }
    found_ = std::move(kept);
}

// Сначала полные, среди равных ближние.
std::vector<CoverSpot> CoverFinder::Search::answer() {
    std::stable_sort(found_.begin(), found_.end(), [&](const Found& a, const Found& b) {
        const bool a_full = a.saves == dangers_.all.size(), b_full = b.saves == dangers_.all.size();
        return a_full != b_full ? a_full : a.spot.path_length_m < b.spot.path_length_m;
    });
    // Место под самим бойцом в ответе остаётся всегда.
    while (found_.size() > query_.max_count) {
        found_.erase(found_.back().spot.is_current ? found_.end() - 2 : found_.end() - 1);
    }
    std::vector<CoverSpot> result;
    for (Found& f : found_) result.push_back(std::move(f.spot));
    return result;
}

std::vector<CoverSpot> CoverFinder::Search::run() {
    add_current();
    const std::size_t all = dangers_.all.size();
    // Просят и неполные: половину ответа оставляем им, иначе далёкие полные места вытеснили бы окоп в двух шагах.
    search(all, dangers_.apart() ? (query_.max_count + 1) / 2 : query_.max_count);
    if (all > 1 && (dangers_.apart() || found_.size() < query_.max_count)) search(1, query_.max_count);
    if (dangers_.apart() && found_.size() > query_.max_count) leave_partial();
    return answer();
}

std::vector<CoverSpot> CoverFinder::find(const CoverQuery& query) const {
    if (query.max_count == 0 || !is_finite(query.from) || !is_finite(query.eye) || !terrain_.contains(ground(query.from))) return {};
    Awareness aware(terrain_, ground_, obstacles_, solids_, index_, query, numbers_.shield_reach_m);
    const Dangers dangers = read_threats(query, aware);
    if (dangers.all.empty()) return {};
    return Search(*this, query, dangers, aware).run();
}

}  // namespace callsign::navigation
