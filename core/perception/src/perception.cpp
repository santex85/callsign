#include "callsign/perception/perception.hpp"

#include <algorithm>
#include <cmath>
#include <optional>
#include <stdexcept>
#include <tuple>
#include <variant>
#include <vector>

#include "callsign/contracts/formulas.hpp"

namespace callsign {
namespace {

constexpr float widest_error = 2.4494897f;  // корень из 6: край треугольного разброса с единичной обычной ошибкой
constexpr float haze_fade = 3.912f;         // закон Кошмидера: на пределе видимости остаётся 2% контраста
constexpr float steepest = 1.5f;            // выше не поднимаем: строго вверх сторона света теряется
constexpr int rows = 8;                     // лучи к телу: 8 высот по 3 точки
constexpr float beside_error_m = 0.1f;      // соседа вплотную не видит, а чувствует: до сантиметра не скажет
constexpr float columns[] = {0.0f, -0.8f, 0.8f};

// Все углы здесь уже в радианах.
struct Numbers {
    float notice_10m_s, notice_100m_s, notice_200m_s, notice_300m_s, sight_limit_m, still_factor, still_factor_night, moving_mps;
    float sharp_half_angle, blind_half_angle;
    float track_memory_s, track_interval_s, track_half_angle;
    std::size_t track_count, flash_count;
    float side_known_m, condition_known_m, beside_m, elbow_m, elbow_s, range_error, side_error;
    float day_lux, light_power, full_sight_lux, starlight_lux, starlight_sight_m;
    float flash_noticed_day, flash_noticed_night, flash_foliage, flash_sight_m, flash_range_error;
    float awake_day_factor, fatigue_loss, observation_factor, wire_notice_m, wire_notice_s, wire_haste, false_alarms_per_min, false_alarm_near_m, false_alarm_far_m;
    float hear_clear_share, hear_edge_chance;
    float quiet_error, shot_error, crack_error, incoming_error, explosion_error, distance_factor, felt_error;

    explicit Numbers(const ParameterTable& table) {
        const auto get = [&](const char* name) { return static_cast<float>(table.at(name).value); };
        const auto angle = [&](const char* name) { return get(name) * pi / 180.0f; };
        notice_10m_s = get("notice_10m_s");
        notice_100m_s = get("notice_100m_s");
        notice_200m_s = get("notice_200m_s");
        notice_300m_s = get("notice_300m_s");
        sight_limit_m = get("sight_limit_m");
        still_factor = get("still_factor");
        still_factor_night = get("still_factor_night");
        moving_mps = get("moving_mps");
        sharp_half_angle = angle("sharp_half_angle_deg");
        blind_half_angle = angle("blind_half_angle_deg");
        track_memory_s = get("track_memory_s");
        track_interval_s = get("track_interval_s");
        track_half_angle = angle("track_half_angle_deg");
        flash_count = static_cast<std::size_t>(std::max(get("flash_count"), 0.0f));
        track_count = static_cast<std::size_t>(std::max(get("track_count"), 0.0f));
        side_known_m = get("side_known_m");
        condition_known_m = get("condition_known_m");
        beside_m = get("beside_m");
        elbow_m = get("elbow_m");
        elbow_s = get("elbow_s");
        range_error = get("range_error");
        side_error = angle("side_error_deg");
        day_lux = get("day_lux");
        light_power = get("light_power");
        full_sight_lux = get("full_sight_lux");
        starlight_lux = get("starlight_lux");
        starlight_sight_m = get("starlight_sight_m");
        flash_noticed_day = get("flash_noticed_day");
        flash_noticed_night = get("flash_noticed_night");
        flash_foliage = get("flash_foliage");
        flash_sight_m = get("flash_sight_m");
        flash_range_error = get("flash_range_error");
        awake_day_factor = get("awake_day_factor");
        fatigue_loss = get("fatigue_loss");
        observation_factor = get("observation_factor");
        wire_notice_m = get("wire_notice_m");
        wire_notice_s = get("wire_notice_s");
        wire_haste = get("wire_haste");
        false_alarms_per_min = get("false_alarms_per_min");
        false_alarm_near_m = get("false_alarm_near_m");
        false_alarm_far_m = get("false_alarm_far_m");
        hear_clear_share = get("hear_clear_share");
        hear_edge_chance = get("hear_edge_chance");
        quiet_error = angle("quiet_error_deg");
        shot_error = angle("shot_error_deg");
        crack_error = angle("crack_error_deg");
        incoming_error = angle("incoming_error_deg");
        explosion_error = angle("explosion_error_deg");
        distance_factor = get("distance_factor");
        felt_error = angle("felt_error_deg");

        const auto check = [](bool ok, const char* message) {
            if (!ok) throw std::invalid_argument(message);
        };
        check(notice_10m_s > 0.0f && notice_10m_s <= notice_100m_s && notice_100m_s <= notice_200m_s && notice_200m_s <= notice_300m_s,
              "дальнего нельзя замечать быстрее ближнего");
        check(sharp_half_angle < blind_half_angle, "sharp_half_angle_deg должен быть меньше blind_half_angle_deg");
        check(track_half_angle < sharp_half_angle, "track_half_angle_deg должен быть меньше sharp_half_angle_deg");
        check(starlight_lux > 0.0f && starlight_lux < full_sight_lux, "ночь должна быть темнее дня");
        check(starlight_sight_m > 0.0f && starlight_sight_m < 300.0f, "ночью нельзя видеть дальше, чем днём");
        check(still_factor > 0.0f && still_factor_night > 0.0f && moving_mps > 0.0f && track_interval_s > 0.0f &&
                  hear_clear_share < 1.0f && distance_factor >= 1.0f,
              "недопустимое число зрения или слуха");
    }
};

constexpr float look_width_m = 3.0f;  // одним взглядом осматривает столько вокруг точки: прикидка

float mix(float from, float to, float share) { return from + (to - from) * share; }

// Угол между направлениями на земле, от 0 до pi.
float angle_between(float a, float b) { return std::abs(std::remainder(a - b, 2.0f * pi)); }

float heading(Vec3 way) { return std::atan2(way.y, way.x); }

// Случайная ошибка: чаще малая, обычная (среднеквадратичная) равна 1, самая большая widest_error.
float error(Random& random) {
    const float first = random.unit();
    return (first + random.unit() - 1.0f) * widest_error;
}

// Направление с ошибкой по горизонту и по высоте.
Vec3 blurred(Vec3 way, float error_rad, Random& random) {
    const float flat = std::hypot(way.x, way.y);
    const float turn = heading(way) + error(random) * error_rad;
    const float rise = std::clamp(std::atan2(way.z, flat) + error(random) * error_rad, -steepest, steepest);
    return {std::cos(rise) * std::cos(turn), std::cos(rise) * std::sin(turn), std::sin(rise)};
}

float chance_over(float seconds, float mean_s) { return 1.0f - std::exp(-seconds / mean_s); }

class Senses final : public Perception {
public:
    Senses(const Terrain& terrain, const BodyShapes& body, const ParameterTable& numbers)
        : terrain_(terrain), body_(body), n_(numbers) {
        if (!body_.complete()) throw std::invalid_argument("не для всех поз есть размеры тела");
        const BodyShape& standing = body_.at(Stance::Standing, false);
        whole_area_ = standing.top_m * standing.half_width_m;
        if (!(whole_area_ > 0.0f)) throw std::invalid_argument("у стоящего нет размеров");
        for (const Stance stance : {Stance::Standing, Stance::Crouching, Stance::Prone}) {
            for (const bool exposed : {false, true}) {
                const BodyShape& shape = body_.at(stance, exposed);
                const float area = shape.top_m * std::max(shape.half_width_m, shape.half_length_m);
                largest_size_ = std::max(largest_size_, std::sqrt(area / whole_area_));
            }
        }
    }

    std::vector<Percept> observe(const PerceptionInput& in) const override {
        std::vector<Percept> result;
        Random random = in.random;
        const float awake = std::pow(n_.awake_day_factor, std::max(in.state.hours_awake, 0.0f) / 24.0f);
        const float attention = awake * (1.0f - n_.fatigue_loss * std::clamp(in.state.fatigue, 0.0f, 1.0f)) *
                                factor(in.character.observation, n_.observation_factor) *
                                factor(outlook(in.character, in.state).grasp, n_.observation_factor);  // опытный знает, на что смотреть и что слышит
        const Vec3 eye = eye_position(body_, in.self.pose);
        feel(in, random, result);
        hear(in, eye, std::min(attention, 1.0f), random, result);
        imagine(in, 1.0f - awake, random, result);
        look(in, eye, attention, random, result);
        check_places(in, eye, attention, result);
        find_wires(in, eye, attention, random, result);
        for (const Flare& flare : in.world.flares) {
            if (!terrain_.visibility({eye, flare.position}).visible) continue;
            const Vec3 way = flare.position - eye;
            const float distance = length(way);
            result.push_back(SeenFlare{distance > 0.0f ? way * (1.0f / distance) : Vec3{0.0f, 0.0f, 1.0f}, flare.age_s});
        }
        return result;
    }

private:
    // --- Почувствовал и выслушал ---

    void feel(const PerceptionInput& in, Random& random, std::vector<Percept>& result) const {
        for (const EventBody& event : in.own_events) {
            if (const auto* miss = std::get_if<NearMiss>(&event)) {
                result.push_back(FeltDanger{miss->weapon, blurred(miss->travel_direction * -1.0f, n_.felt_error, random), n_.felt_error,
                                            miss->distance_m});
            } else if (const auto* hit = std::get_if<Hit>(&event)) {
                result.push_back(FeltDanger{hit->weapon, blurred(hit->travel_direction * -1.0f, n_.felt_error, random), n_.felt_error, 0.0f});
            } else if (const auto* told = std::get_if<ReportGiven>(&event)) {
                result.push_back(listened(*told, in, random));
            } else if (const auto* tripped = std::get_if<WireTripped>(&event)) {
                result.push_back(FoundWire{tripped->wire});
            }
        }
    }

    // Слова разобрал точно. Где стоит говорящий, знает только на слух.
    HeardReport listened(const ReportGiven& told, const PerceptionInput& in, Random& random) const {
        HeardReport report{told.speaker, told.kind, told.place, told.place_error_m, told.confidence, told.moved_from, told.about, told.wire};
        if (told.kind != ReportKind::Wounded && told.kind != ReportKind::LowAmmo) return report;  // место названо
        const Vec3 here = in.self.pose.position;
        const HeardSound voice = heard(SoundKind::Voice, told.from - here, random);
        report.place = here + voice.direction * *voice.distance_m;
        report.place_error_m = *voice.distance_m * voice.direction_error_rad;
        return report;
    }

    // --- Слух ---

    float hearing_error(SoundKind kind) const {
        switch (kind) {
            case SoundKind::Shot: return n_.shot_error;
            case SoundKind::BulletCrack: return n_.crack_error;
            case SoundKind::Incoming: return n_.incoming_error;
            case SoundKind::Explosion: return n_.explosion_error;
            case SoundKind::Footsteps:
            case SoundKind::Reload:
            case SoundKind::Voice: break;
        }
        return n_.quiet_error;
    }

    HeardSound heard(SoundKind kind, Vec3 way, Random& random) const {
        HeardSound sound{kind, blurred(way, hearing_error(kind), random), hearing_error(kind), std::nullopt};
        const float factor = std::pow(n_.distance_factor, error(random) / widest_error);
        if (kind != SoundKind::BulletCrack && kind != SoundKind::Incoming) sound.distance_m = length(way) * factor;
        return sound;
    }

    void hear(const PerceptionInput& in, Vec3 ear, float attention, Random& random, std::vector<Percept>& result) const {
        // Щелчки за один шаг сливаются в один, ближайший: пуля летит мимо многих, и от одной приходит несколько.
        const Sound* crack = nullptr;
        for (const Sound& sound : in.sounds) {
            if (sound.kind == SoundKind::BulletCrack && (!crack || length(sound.origin - ear) < length(crack->origin - ear))) crack = &sound;
        }
        for (const Sound& sound : in.sounds) {
            if (sound.kind == SoundKind::BulletCrack && &sound != crack) continue;
            const Vec3 way = sound.origin - ear;
            const float share = std::hypot(way.x, way.y) / sound.audible_radius_m;
            if (!(share <= 1.0f)) continue;
            const float faint = std::clamp((share - n_.hear_clear_share) / (1.0f - n_.hear_clear_share), 0.0f, 1.0f);
            if (random.chance(mix(1.0f, n_.hear_edge_chance * attention, faint))) result.push_back(heard(sound.kind, way, random));
        }
    }

    // Почудилось. Настоящих людей и звуков эта функция не видит.
    void imagine(const PerceptionInput& in, float sleepless, Random& random, std::vector<Percept>& result) const {
        const float per_second = n_.false_alarms_per_min / 60.0f * sleepless * darkness(daylight(in.world.environment));
        if (!random.chance(per_second * in.clock.dt())) return;
        const float turn = random.between(-pi, pi);
        const float distance = random.between(n_.false_alarm_near_m, n_.false_alarm_far_m);
        result.push_back(heard(SoundKind::Footsteps, Vec3{std::cos(turn), std::sin(turn), 0.0f} * distance, random));
    }

    // --- Свет ---

    float daylight(const Environment& environment) const {
        return n_.day_lux * std::pow(std::clamp(environment.light, 0.0f, 1.0f), n_.light_power);
    }

    // 1 светло как днём, 0 свет звёзд, меньше нуля ещё темнее. Глаз чувствует свет логарифмически.
    float brightness(float lux) const {
        return std::min(std::log(lux / n_.starlight_lux) / std::log(n_.full_sight_lux / n_.starlight_lux), 1.0f);
    }

    float darkness(float lux) const { return 1.0f - std::clamp(brightness(lux), 0.0f, 1.0f); }

    // Во сколько раз ближе, чем днём, надо подойти, чтобы увидеть то же. В полной темноте ноль.
    float sight_scale(float lux) const {
        return lux > 0.0f ? std::pow(n_.starlight_sight_m / 300.0f, 1.0f - brightness(lux)) : 0.0f;
    }

    // --- Зрение ---

    struct Target {
        const Body& body;
        const BodyShape& shape;
        Vec3 way;             // от глаз к месту, где он стоит
        float distance = 0.0f;
        float half_width = 0.0f;  // поперёк взгляда
        float sector = 0.0f;  // 0..1, насколько он попадает в поле зрения
        bool followed = false;
        float search = 1.0f;  // какую долю обычного времени его ищут
    };

    float sector(const Pose& self, Vec3 way) const {
        if (std::hypot(way.x, way.y) < 0.01f) return 1.0f;
        const float away = angle_between(heading(way), self.facing_rad);
        return std::clamp((n_.blind_half_angle - away) / (n_.blind_half_angle - n_.sharp_half_angle), 0.0f, 1.0f);
    }

    // Сколько контраста осталось после дымки.
    static float contrast(const Environment& environment, float distance) {
        return environment.haze_visibility_m > 0.0f ? std::exp(-haze_fade * distance / environment.haze_visibility_m) : 1.0f;
    }

    // Видимое расстояние. part: доля силуэта, которую видно. Для мелкой цели важна площадь, умноженная на контраст
    // (закон Рикко), поэтому из них берётся корень.
    float apparent_m(const Target& target, const Environment& environment, float lux, float part) const {
        if (environment.haze_visibility_m > 0.0f && target.distance > environment.haze_visibility_m) return n_.sight_limit_m + 1.0f;
        const float area = target.shape.top_m * target.half_width / whole_area_ * part;
        const float size = std::sqrt(area * contrast(environment, target.distance)) * sight_scale(lux);
        return size > 0.0f ? target.distance / size : n_.sight_limit_m + 1.0f;
    }

    // Сколько секунд в среднем ищут идущего. Между измерениями ровный рост в логарифме.
    float notice_s(float apparent) const {
        const auto between = [&](float near_m, float near_s, float far_m, float far_s) {
            return near_s * std::pow(far_s / near_s, (apparent - near_m) / (far_m - near_m));
        };
        if (apparent <= 10.0f) return n_.notice_10m_s;
        if (apparent <= 100.0f) return between(10.0f, n_.notice_10m_s, 100.0f, n_.notice_100m_s);
        if (apparent <= 200.0f) return between(100.0f, n_.notice_100m_s, 200.0f, n_.notice_200m_s);
        return between(200.0f, n_.notice_200m_s, 300.0f, n_.notice_300m_s);
    }

    // Вероятность заметить за этот шаг. С ростом part и lux не падает: на этом держится отбор в look.
    float notice_chance(const Target& target, const PerceptionInput& in, float attention, float lux, float part) const {
        const float apparent = apparent_m(target, in.world.environment, lux, part);
        if (!(apparent <= n_.sight_limit_m)) return 0.0f;
        float mean_s = n_.track_interval_s;
        if (!target.followed) {
            const float still = 1.0f - std::min(length(target.body.velocity) / n_.moving_mps, 1.0f);
            // Берём фон, а не свет на цели: иначе освещённого могли бы замечать хуже, чем тёмного.
            const float dark = darkness(daylight(in.world.environment));
            mean_s = std::max(notice_s(apparent) * mix(1.0f, mix(n_.still_factor, n_.still_factor_night, dark), still) * target.search, n_.track_interval_s);
        }
        return chance_over(in.clock.dt(), mean_s / (attention * target.sector));
    }

    float visible_part(Vec3 eye, const Target& target) const {
        const float flat = std::hypot(target.way.x, target.way.y);
        const Vec3 side = flat > 0.0f ? Vec3{-target.way.y / flat, target.way.x / flat, 0.0f} * target.half_width : Vec3{};
        int seen = 0;
        for (int row = 0; row < rows; ++row) {
            const Vec3 middle = target.body.pose.position + Vec3{0.0f, 0.0f, target.shape.top_m * (static_cast<float>(row) + 0.5f) / rows};
            for (const float column : columns) seen += terrain_.visibility({eye, middle + side * column}).visible ? 1 : 0;
        }
        return static_cast<float>(seen) / static_cast<float>(rows * std::size(columns));
    }

    // Вплотную: чувствует плечом и слышит, куда бы ни смотрел. Через стенку окопа не чувствует.
    bool beside(const Pose& own, const Pose& other) const {
        if (length(other.position - own.position) > n_.beside_m) return false;
        const Vec3 up{0.0f, 0.0f, 0.2f};  // высота лежащего: так хватает и лежащих рядом
        return terrain_.visibility({own.position + up, other.position + up}).visible;
    }

    // Сколько света падает на тело. open: считать, что мины ничем не закрыты.
    float lux_on(const Target& target, const PerceptionInput& in, float background, bool open) const {
        const Vec3 chest = target.body.pose.position + Vec3{0.0f, 0.0f, target.shape.top_m * 0.75f};
        for (const Flare& flare : in.world.flares) {
            const Vec3 way = chest - flare.position;
            if (open || terrain_.visibility({flare.position, chest}).visible) background += flare.intensity_cd / std::max(dot(way, way), 1.0f);
        }
        return background;
    }

    // Вероятность заметить вспышку, пока не проверено, что она не закрыта.
    float flash_chance(const Target& target, const PerceptionInput& in, float attention, float dark) const {
        if (!target.body.fired || target.distance > n_.flash_sight_m) return 0.0f;
        return mix(n_.flash_noticed_day, n_.flash_noticed_night, dark) * std::min(attention, 1.0f) * target.sector *
               std::sqrt(contrast(in.world.environment, target.distance));
    }

    // Сколько вспышки доходит: 1 открыта, 0 закрыта. Взгляд листва останавливает, а отсвет в темноте нет.
    float flash_passes(Vec3 eye, const Target& target, float dark) const {
        const Vec3 muzzle = muzzle_position(body_, target.body.pose);
        if (terrain_.visibility({eye, muzzle}).visible) return 1.0f;
        const float through = n_.flash_foliage * dark;
        return through > 0.0f && terrain_.visibility({eye, muzzle, RayKind::Bullet}).visible ? through : 0.0f;
    }

    // За кем боец следит. Берём только его память: где, как ему кажется, этот человек.
    // Внимания хватает на нескольких: сначала чужие и непонятные, среди них ближние.
    struct Followed {
        FighterId subject;
        float direction = 0.0f;
        bool friendly = false;
        float distance = 0.0f;
    };
    std::vector<Followed> followed_by(const PerceptionInput& in, Vec3 eye) const {
        std::vector<Followed> result;
        if (!in.known) return result;
        for (const Contact& contact : in.known->contacts) {
            if (!contact.subject) continue;
            if (static_cast<float>(in.clock.tick - contact.last_noticed) * in.clock.dt() > n_.track_memory_s) continue;
            const Vec3 way = contact.last_position - eye;
            result.push_back({*contact.subject, heading(way), contact.side == in.self.side, length(way)});
        }
        if (result.size() > n_.track_count) {
            std::sort(result.begin(), result.end(), [](const Followed& a, const Followed& b) {
                return std::tie(a.friendly, a.distance, a.subject) < std::tie(b.friendly, b.distance, b.subject);
            });
            result.resize(n_.track_count);
        }
        return result;
    }
    bool follows(const std::vector<Followed>& followed, FighterId id, Vec3 way) const {
        return std::any_of(followed.begin(), followed.end(), [&](const Followed& each) {
            return each.subject == id && angle_between(each.direction, heading(way)) <= n_.track_half_angle;
        });
    }

    // Где ищет взглядом: там, где помнит или слышал врага либо неизвестно кого. Своих он так не ищет.
    std::vector<float> expected_by(const PerceptionInput& in, Vec3 eye) const {
        std::vector<float> result;
        if (!in.known) return result;
        for (const Contact& contact : in.known->contacts) {
            if (contact.side == in.self.side || contact.condition.value_or(Condition::Active) != Condition::Active) continue;
            result.push_back(heading(contact.last_position - eye));
        }
        return result;
    }
    // Какую долю обычного времени ищет. Начинает с места, где помнит врага, и осматривает всё дальше вокруг.
    // Поэтому время растёт с углом от этого места, а дальше sharp_half_angle память уже не помогает.
    float search_share(const std::vector<float>& expected, Vec3 way) const {
        float nearest = n_.sharp_half_angle;
        for (const float direction : expected) nearest = std::min(nearest, angle_between(direction, heading(way)));
        return std::max(nearest, n_.track_half_angle) / n_.sharp_half_angle;
    }

    Vec3 misjudged(const Target& target, float range_error, Random& random) const {
        const float along = std::pow(1.0f + range_error, error(random));
        const float across = error(random) * n_.side_error;
        return target.body.pose.position +
               Vec3{target.way.x * (along - 1.0f) - target.way.y * across, target.way.y * (along - 1.0f) + target.way.x * across, 0.0f};
    }

    // Смотрит туда, где помнит людей. Судит только по памяти: есть ли там кто на самом деле, эта функция не знает.
    // Считает так, будто человек там лежит: если лежащего отсюда не увидеть, то и пустота ничего не доказывает.
    void check_places(const PerceptionInput& in, Vec3 eye, float attention, std::vector<Percept>& result) const {
        constexpr Tick every = 5;  // четыре раза в секунду: лучи дорогие
        if (!in.known || (in.clock.tick + in.self.id.value) % every != 0) return;
        const float lux = daylight(in.world.environment);
        const BodyShape& shape = body_.at(Stance::Prone, false);
        for (const Contact& contact : in.known->contacts) {
            if (contact.last_noticed + every >= in.clock.tick || contact.gone_since) continue;
            if (contact.condition && *contact.condition != Condition::Active) continue;  // упавший никуда не ушёл
            const Vec3 way = contact.last_position - eye;
            const float in_sector = sector(in.self.pose, way);
            if (in_sector < 1.0f) continue;
            const Body nobody;
            const Target target{nobody, shape, way, length(way), shape.half_width_m, in_sector, false};
            const float apparent = apparent_m(target, in.world.environment, lux, 1.0f);
            if (!(apparent <= n_.sight_limit_m)) continue;
            const float seconds = static_cast<float>(every) * in.clock.dt();
            // Чем хуже помнит место, тем большую площадь надо осмотреть.
            const float area = std::min(1.0f, look_width_m / std::max(contact.position_error_m, 0.1f));
            const float missed = area * chance_over(seconds, notice_s(apparent) * n_.still_factor / attention);
            const Vec3 lying{0.0f, 0.0f, shape.top_m * 0.75f};
            if (terrain_.visibility({eye, contact.last_position + lying}).visible) result.push_back(LookedEmpty{contact.id, missed});
        }
    }

    // Растяжка под ногами: проволоку видно только вблизи и только тому, кто смотрит вперёд. Бегущий смотрит не туда.
    void find_wires(const PerceptionInput& in, Vec3 eye, float attention, Random& random, std::vector<Percept>& result) const {
        for (const Tripwire& wire : in.world.tripwires) {
            const Vec3 along = wire.to - wire.from, off = eye - wire.from;
            const float share = std::clamp((off.x * along.x + off.y * along.y) / (along.x * along.x + along.y * along.y), 0.0f, 1.0f);
            const Vec3 way = wire.from + along * share - eye;
            if (std::hypot(way.x, way.y) > n_.wire_notice_m || sector(in.self.pose, way) <= 0.0f) continue;
            if (in.known && std::ranges::find(in.known->tripwires, wire) != in.known->tripwires.end()) continue;
            const float haste = 1.0f + n_.wire_haste * length(in.self.velocity);
            if (random.chance(chance_over(in.clock.dt(), n_.wire_notice_s * haste / attention))) result.push_back(FoundWire{wire});
        }
    }

    // Дорогое здесь это лучи. Поэтому сначала бросаем жребий так, будто цель вся на виду и освещена, и только
    // если он выпал, пускаем лучи и проверяем тот же жребий на настоящей вероятности. Ответ от этого не меняется.
    void look(const PerceptionInput& in, Vec3 eye, float attention, Random& random, std::vector<Percept>& result) const {
        const Environment& environment = in.world.environment;
        const float background = daylight(environment);
        const float dark = darkness(background);
        const std::vector<Followed> followed = followed_by(in, eye);
        const std::vector<float> expected = expected_by(in, eye);
        const float sight_m = n_.sight_limit_m * largest_size_ * (in.world.flares.empty() ? sight_scale(background) : 1.0f);

        // Быстрее этого не заметить никого. Почти всех соседей отсеивает уже это сравнение.
        const float fastest_s = n_.notice_10m_s * std::min({1.0f, n_.still_factor, n_.still_factor_night}) / attention;
        const float at_best = chance_over(in.clock.dt(), fastest_s);
        const float at_best_followed = std::max(at_best, chance_over(in.clock.dt(), n_.track_interval_s / attention));
        const auto is_followed = [&](FighterId id) {
            return std::any_of(followed.begin(), followed.end(), [&](const Followed& each) { return each.subject == id; });
        };

        const auto look_at = [&](FighterId id) {
            const Body& body = in.world.bodies[id.value];
            if (id == in.self.id) return;
            const float draw = random.unit();
            if (beside(in.self.pose, body.pose)) {
                result.push_back(SeenFighter{id, body.side, body.pose.position, beside_error_m, body.pose.stance, body.fired, body.condition});
                return;
            }
            // Чувство локтя: своего рядом боец проверяет взглядом и голосом, где бы сам ни лежал и куда бы ни смотрел.
            const float apart_m = length(body.pose.position - in.self.pose.position);
            if (body.side == in.self.side && apart_m < n_.elbow_m && draw < chance_over(in.clock.dt(), n_.elbow_s / attention)) {
                result.push_back(SeenFighter{id, body.side, body.pose.position, std::max(beside_error_m, apart_m * n_.range_error), body.pose.stance, body.fired, body.condition});
                return;
            }
            if (!body.fired && draw >= at_best_followed) return;
            const Vec3 way = body.pose.position - eye;
            const float search = body.side == in.self.side ? 1.0f : search_share(expected, way);
            if (!body.fired && draw >= at_best && search >= 1.0f && !is_followed(id)) return;
            const float distance = length(way);
            if (distance > sight_m && !body.fired) return;
            const float in_sector = sector(in.self.pose, way);
            if (in_sector <= 0.0f) return;
            const BodyShape& shape = body_.at(body.pose);
            const float turned = heading(way) - body.pose.facing_rad;
            const Target target{body, shape, way, distance,
                                std::hypot(shape.half_width_m * std::cos(turned), shape.half_length_m * std::sin(turned)),
                                in_sector, follows(followed, id, way), search};

            bool seen = false;
            float apparent = 0.0f;
            if (draw < notice_chance(target, in, attention, lux_on(target, in, background, true), 1.0f)) {
                const float part = visible_part(eye, target);
                if (part > 0.0f) {
                    const float lux = lux_on(target, in, background, false);
                    seen = draw < notice_chance(target, in, attention, lux, part);
                    apparent = apparent_m(target, environment, lux, part);
                }
            }
            bool flash = false;
            if (body.fired) {
                const float flash_draw = random.unit(), open = flash_chance(target, in, attention, dark);
                flash = flash_draw < open && flash_draw < open * flash_passes(eye, target, dark);
            }
            if (!seen && !flash) return;

            SeenFighter report;
            report.firing = flash;
            const float range_error = seen ? n_.range_error : n_.flash_range_error;
            report.position = misjudged(target, range_error, random);
            // От показавшегося места: настоящего расстояния боец не знает.
            report.position_error_m = length(report.position - eye) * std::hypot(range_error, n_.side_error);
            if (seen) {
                report.subject = id;
                report.stance = body.pose.stance;
                if (apparent <= n_.side_known_m) report.side = body.side;
            }
            // Кто стоит, движется или стреляет, тот точно в строю. Про лежащего неподвижно это видно только вблизи.
            const bool lies_still = body.pose.stance == Stance::Prone && length(body.velocity) < 0.01f;
            if (flash || (seen && (!lies_still || apparent <= n_.condition_known_m))) report.condition = body.condition;
            result.push_back(report);
        };
        // Людей ищем там, где их можно увидеть, а дальше смотрим только на стрелявших. Иначе каждый перебирал бы всех.
        const Vec2 here = ground(in.self.pose.position);
        in.world.nearby.for_each_near(here, sight_m, look_at);
        std::vector<FighterId> far;
        for (const FighterId id : in.world.shooters) {
            const Vec3 place = in.world.bodies[id.value].pose.position;
            const float dx = place.x - here.x, dy = place.y - here.y, square = dx * dx + dy * dy;
            if (square > sight_m * sight_m && square <= n_.flash_sight_m * n_.flash_sight_m) far.push_back(id);
        }
        // Вспышек в большом бою больше, чем можно разглядеть за шаг. Берём случайные, у всех подходящих шанс одинаковый.
        const std::size_t count = std::min(far.size(), n_.flash_count);
        for (std::size_t i = 0; i < count; ++i) {
            if (far.size() > n_.flash_count) std::swap(far[i], far[i + random.next() % (far.size() - i)]);
            look_at(far[i]);
        }
    }

    const Terrain& terrain_;
    BodyShapes body_;
    Numbers n_;
    float whole_area_ = 0.0f;    // силуэт стоящего, от него считаем остальные
    float largest_size_ = 0.0f;  // во сколько раз самый заметный силуэт больше него по размеру
};

}  // namespace

std::unique_ptr<Perception> make_perception(const Terrain& terrain, const BodyShapes& body, const ParameterTable& numbers) {
    return std::make_unique<Senses>(terrain, body, numbers);
}

}  // namespace callsign
