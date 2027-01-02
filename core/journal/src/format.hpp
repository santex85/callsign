#pragma once

#include <bit>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <typeinfo>
#include <utility>
#include <variant>
#include <vector>

#include "callsign/contracts/digest.hpp"
#include "callsign/contracts/parts.hpp"

// Как общие типы превращаются в байты и обратно.
//
// Файл: подпись, версия, отпечаток типов, затем куски. Кусок Head один, дальше Frame на каждый шаг, в конце End.
// У куска Frame есть номер шага, у End число шагов. Поэтому пропавший или повторённый шаг виден сразу при открытии.
// Кадр состоит из блоков: общий (события, решения, снаряды) и по fighter_blocks на каждого бойца.

namespace callsign::record_format {

using Bytes = std::vector<std::uint8_t>;

inline constexpr std::string_view signature = "CALLSIGN";
// Поднять, если смысл данных изменился, а поля нет: вставлено или переставлено значение enum, число стало
// в других единицах. Это само не поймается. Новое или переименованное поле не даст собрать код,
// перестановку полей заметит schema().
inline constexpr std::uint32_t version = 2;
inline constexpr std::size_t whole_frame_every = 100;
inline constexpr std::size_t fighter_blocks = 6;

enum class ChunkKind : std::uint32_t { Head = 1, Frame = 2, End = 3 };

template <class T>
concept Scalar = std::is_arithmetic_v<T> || std::is_enum_v<T>;

template <class Named, class Placed>
bool same_fields(const Named& named, const Placed& placed) {
    if constexpr (!std::same_as<Named, Placed>) return false;
    else {
        return [&]<std::size_t... I>(std::index_sequence<I...>) {
            return ((&std::get<I>(named) == &std::get<I>(placed)) && ...);
        }(std::make_index_sequence<std::tuple_size_v<Named>>{});
    }
}

// Поля перечислены один раз и для записи, и для чтения, под настоящими именами.
// Их число сверяет structured binding, имена сверяет наследник Type##Names: в нём имя значит само поле типа.
// in_order отвечает, стоят ли поля в типе в том же порядке, что и здесь.
#define CALLSIGN_FIELDS(Type, ...)                               \
    struct Type##Names : Type {                                  \
        auto all() { return std::tie(__VA_ARGS__); }             \
    };                                                           \
    inline bool in_order(std::type_identity<Type>) {             \
        Type##Names object;                                      \
        const auto named = object.all();                         \
        auto& [__VA_ARGS__] = static_cast<Type&>(object);        \
        return same_fields(named, std::tie(__VA_ARGS__));        \
    }                                                            \
    template <class Archive, class Value>                        \
        requires std::same_as<std::remove_const_t<Value>, Type>  \
    void fields(Archive& archive, Value& object) {               \
        auto& [__VA_ARGS__] = object;                            \
        archive.names(#Type "{" #__VA_ARGS__ "}");               \
        archive(__VA_ARGS__);                                    \
    }

CALLSIGN_FIELDS(FighterId, value)
CALLSIGN_FIELDS(WeaponId, value)
CALLSIGN_FIELDS(ThreatTypeId, value)
CALLSIGN_FIELDS(FlareTypeId, value)
CALLSIGN_FIELDS(Vec3, x, y, z)
CALLSIGN_FIELDS(Clock, tick, ticks_per_second)
CALLSIGN_FIELDS(Pose, position, facing_rad, stance, exposed)
CALLSIGN_FIELDS(Loadout, weapon, rounds_loaded, rounds_spare, grenade, grenades, bandages)
CALLSIGN_FIELDS(Body, id, side, pose, loadout, condition, velocity, fired)
CALLSIGN_FIELDS(Character, composure, discipline, initiative, care, observation, endurance)
CALLSIGN_FIELDS(Wound, region, severity, bleeding)
CALLSIGN_FIELDS(Influence, kind, strength, times, lasting)
CALLSIGN_FIELDS(FighterState, suppression, fear, fear_stage, fatigue, hours_awake, stress, blood_loss, wounds,
                trust_in_commander, experience, condition, occupied, influences, under_fire)
CALLSIGN_FIELDS(Order, kind, place, radius_m, risk, watch, quietly)
CALLSIGN_FIELDS(Threat, type, direction, direction_error_rad, source, confidence, time_to_react_s, danger, saved_by,
                can_respond)
CALLSIGN_FIELDS(Contact, id, subject, side, last_position, position_error_m, confidence, last_noticed, condition,
                stance, fired_at_me, still_since, gone_since, said_wounded, said_low_ammo, told_at, shot_at)
CALLSIGN_FIELDS(FamiliarArea, center, radius_m)
CALLSIGN_FIELDS(Tripwire, from, to, side)
CALLSIGN_FIELDS(Knowledge, contacts, threats, familiar, next_contact_id, tripwires)
CALLSIGN_FIELDS(Action, kind, target, stance, target_stance, rounds, job)
CALLSIGN_FIELDS(ActionProgress, action, phase, elapsed_s, route, route_step, blocked_s, grenade)
CALLSIGN_FIELDS(WeighedArgument, argument, weight)
CALLSIGN_FIELDS(Reason, text, arguments)
CALLSIGN_FIELDS(RejectedOption, action, score, reason)
CALLSIGN_FIELDS(Decision, keep_current, action, score, reason, rejected)
CALLSIGN_FIELDS(DecisionRecord, fighter, decision)
CALLSIGN_FIELDS(Projectile, id, shooter, weapon, position, velocity, age_s, fuze_s)
CALLSIGN_FIELDS(ShotFired, weapon, muzzle)
CALLSIGN_FIELDS(NearMiss, target, weapon, closest_point, travel_direction, distance_m)
CALLSIGN_FIELDS(Hit, target, weapon, travel_direction, wound)
CALLSIGN_FIELDS(Explosion, weapon, position)
CALLSIGN_FIELDS(Sound, kind, origin, audible_radius_m)
CALLSIGN_FIELDS(SelfAid, target, wound_index, bleeding_stopped)
CALLSIGN_FIELDS(FlareLit, type, position)
CALLSIGN_FIELDS(Why, motive, lived)
CALLSIGN_FIELDS(OrderGiven, target, order, from, audible_radius_m, reason, why, calm)
CALLSIGN_FIELDS(ReportGiven, target, speaker, kind, place, place_error_m, confidence, moved_from, from, audible_radius_m, about, wire)
CALLSIGN_FIELDS(WireTripped, target, wire)
CALLSIGN_FIELDS(LivedThrough, target, kind, about)
CALLSIGN_FIELDS(PlayerAsked, target, kind, place, risk)
CALLSIGN_FIELDS(Event, cause, body)
CALLSIGN_FIELDS(MapTile, x, y, heights)
CALLSIGN_FIELDS(Obstacle, min, max, material)
CALLSIGN_FIELDS(MapDesc, cell_m, tile_cells, tiles_x, tiles_y, tiles, obstacles, tripwires, tripwire_charge)
CALLSIGN_FIELDS(Environment, light, haze_visibility_m)
CALLSIGN_FIELDS(Launch, shooter, weapon, muzzle, aim_point, aim_error_rad)
CALLSIGN_FIELDS(ScriptedLaunch, tick, launch)
CALLSIGN_FIELDS(ScriptedFlare, tick, type, position)
CALLSIGN_FIELDS(FighterSpec, name, side, pose, loadout, character, state, order, knowledge)
CALLSIGN_FIELDS(SquadSpec, members, task, rally, attack_from, helpers_at, approaches, medic, radio, ways, enemy_places, trench, firepower)
CALLSIGN_FIELDS(BattleSetup, seed, map, environment, fighters, scripted_launches, scripted_flares, squads)
CALLSIGN_FIELDS(Parameter, value, min, max, provenance, note)
CALLSIGN_FIELDS(WeaponType, name, kind, numbers)
CALLSIGN_FIELDS(ThreatType, name, saved_by, can_respond, numbers)
CALLSIGN_FIELDS(BodyShape, eye_m, muzzle_m, top_m, half_width_m, half_length_m)
CALLSIGN_FIELDS(FlareType, name, numbers)
CALLSIGN_FIELDS(Catalog, weapons, threats, body, flares)

#undef CALLSIGN_FIELDS

// Размеры тела спрятаны внутри типа, поэтому перебираются по позам.
template <class Visit>
void each_body_shape(Visit&& visit) {
    static_assert(sizeof(BodyShapes) == 6 * sizeof(std::optional<BodyShape>), "добавилась поза: перечислить её здесь");
    for (const Stance stance : {Stance::Standing, Stance::Crouching, Stance::Prone}) {
        for (const bool exposed : {false, true}) visit(stance, exposed);
    }
}

// Блоки бойца: то, что меняется вместе, лежит вместе, тогда разница с прошлым шагом короткая.
// Число вызовов block равно fighter_blocks.
template <class BodyT, class MindT, class Block>
void each_fighter_block(BodyT& body, MindT& mind, Block&& block) {
    // Новое поле не даст собрать код, пока не попадёт в один из блоков.
    [[maybe_unused]] auto& [f1, f2, f3, f4, f5, f6, f7] = mind;
    block(body);
    block(mind.character, mind.order);
    block(mind.state);
    block(mind.knowledge);
    block(mind.activity);
    block(mind.reason, mind.decided_at);
}

// Общий блок кадра. Бойцы из bodies и minds идут своими блоками.
template <class FrameT, class Block>
void common_block(FrameT& frame, Block&& block) {
    [[maybe_unused]] auto& [f1, f2, f3, f4, f5, f6] = frame;
    block(frame.clock, frame.projectiles, frame.events, frame.decisions);
}

class Writer {
public:
    explicit Writer(Bytes& out) : out_(out) {}

    template <class... T>
    void operator()(const T&... values) {
        (put(values), ...);
    }
    void names(std::string_view) {}

private:
    void put_bits(std::uint64_t bits, std::size_t size) {
        for (std::size_t i = 0; i < size; ++i) out_.push_back(static_cast<std::uint8_t>(bits >> (8 * i)));
    }
    void put_size(std::size_t size) {
        if (size > UINT32_MAX) throw std::length_error("список слишком длинный для записи");
        put_bits(size, 4);
    }

    template <Scalar T>
    void put(const T& v) {
        if constexpr (std::same_as<T, float>) put_bits(std::bit_cast<std::uint32_t>(v), 4);
        else if constexpr (std::same_as<T, double>) put_bits(std::bit_cast<std::uint64_t>(v), 8);
        else put_bits(static_cast<std::uint64_t>(v), sizeof(T));
    }
    void put(const std::string& v) {
        put_size(v.size());
        out_.insert(out_.end(), v.begin(), v.end());
    }
    template <class T>
    void put(const std::span<const T>& v) {
        put_size(v.size());
        for (const T& item : v) put(item);
    }
    template <class T>
    void put(const std::vector<T>& v) {
        put(std::span<const T>(v));
    }
    template <class T>
    void put(const std::optional<T>& v) {
        put(v.has_value());
        if (v) put(*v);
    }
    template <class... T>
    void put(const std::variant<T...>& v) {
        put(static_cast<std::uint8_t>(v.index()));
        std::visit([this](const auto& item) { this->put(item); }, v);
    }
    void put(const ParameterTable& v) {
        put_size(v.all().size());
        for (const auto& [name, parameter] : v.all()) (*this)(name, parameter);
    }
    void put(const BodyShapes& v) {
        each_body_shape([&](Stance stance, bool exposed) {
            put(v.contains(stance, exposed) ? std::optional(v.at(stance, exposed)) : std::nullopt);
        });
    }
    template <class T>
    void put(const T& v) {
        fields(*this, v);
    }

    Bytes& out_;
};

// Байты уже сверены с контрольной суммой. Проверки здесь только затем, чтобы ошибка не портила память.
class Reader {
public:
    explicit Reader(std::span<const std::uint8_t> in) : in_(in) {}

    template <class... T>
    void operator()(T&... values) {
        (get(values), ...);
    }
    void names(std::string_view) {}

    std::size_t left() const { return in_.size() - at_; }
    void expect_end() const { require(left() == 0); }

private:
    static void require(bool ok) {
        if (!ok) throw std::runtime_error("данные не разобрать");
    }
    std::uint64_t get_bits(std::size_t size) {
        require(left() >= size);
        std::uint64_t bits = 0;
        for (std::size_t i = 0; i < size; ++i) bits |= std::uint64_t{in_[at_ + i]} << (8 * i);
        at_ += size;
        return bits;
    }
    // Любой элемент занимает хотя бы байт, поэтому длиннее остатка список быть не может.
    std::size_t get_size() {
        const auto size = static_cast<std::size_t>(get_bits(4));
        require(size <= left());
        return size;
    }

    template <Scalar T>
    void get(T& v) {
        if constexpr (std::same_as<T, float>) v = std::bit_cast<float>(static_cast<std::uint32_t>(get_bits(4)));
        else if constexpr (std::same_as<T, double>) v = std::bit_cast<double>(get_bits(8));
        else v = static_cast<T>(get_bits(sizeof(T)));
    }
    void get(std::string& v) {
        const std::size_t size = get_size();
        v.resize(size);
        if (size > 0) std::memcpy(v.data(), in_.data() + at_, size);
        at_ += size;
    }
    template <class T>
    void get(std::vector<T>& v) {
        const std::size_t size = get_size();
        v.clear();
        for (std::size_t i = 0; i < size; ++i) get(v.emplace_back());
    }
    template <class T>
    void get(std::optional<T>& v) {
        bool has = false;
        get(has);
        v.reset();
        if (has) get(v.emplace());
    }
    template <class... T>
    void get(std::variant<T...>& v) {
        std::uint8_t index = 0;
        get(index);
        require(index < sizeof...(T));
        std::uint8_t i = 0;
        ((i++ == index ? get(v.template emplace<T>()) : void()), ...);
    }
    void get(ParameterTable& v) {
        v = {};
        const std::size_t size = get_size();
        for (std::size_t i = 0; i < size; ++i) {
            std::string name;
            Parameter parameter;
            (*this)(name, parameter);
            v.set(std::move(name), std::move(parameter));
        }
    }
    void get(BodyShapes& v) {
        v = {};
        each_body_shape([&](Stance stance, bool exposed) {
            std::optional<BodyShape> shape;
            get(shape);
            if (shape) v.set(stance, exposed, *shape);
        });
    }
    template <class T>
    void get(T& v) {
        fields(*this, v);
    }

    std::span<const std::uint8_t> in_;
    std::size_t at_ = 0;
};

// Описание всех записанных типов строкой: имена полей, их порядок и размеры чисел.
class SchemaText {
public:
    template <class... T>
    void operator()(T&...) {
        (describe(std::type_identity<std::remove_const_t<T>>{}), ...);
    }
    void names(std::string_view names) { text_ += names; }
    const std::string& text() const { return text_; }

private:
    template <Scalar T>
    void describe(std::type_identity<T>) {
        text_ += std::is_floating_point_v<T> ? 'f' : std::is_enum_v<T> ? 'e' : 'i';
        text_ += std::to_string(sizeof(T));
    }
    void describe(std::type_identity<std::string>) { text_ += 's'; }
    template <class T>
    void describe(std::type_identity<std::vector<T>>) {
        text_ += '*';
        describe(std::type_identity<T>{});
    }
    template <class T>
    void describe(std::type_identity<std::optional<T>>) {
        text_ += '?';
        describe(std::type_identity<T>{});
    }
    template <class... T>
    void describe(std::type_identity<std::variant<T...>>) {
        text_ += '|';
        (describe(std::type_identity<T>{}), ...);
    }
    void describe(std::type_identity<ParameterTable>) {
        text_ += '%';
        describe(std::type_identity<Parameter>{});
    }
    void describe(std::type_identity<BodyShapes>) {
        text_ += '#';
        describe(std::type_identity<BodyShape>{});
    }
    template <class T>
    void describe(std::type_identity<T> type) {
        if (!in_order(type)) {
            throw std::logic_error("поля общего типа переставлены, поправить порядок в core/journal/src/format.hpp: " +
                                   std::string(typeid(T).name()));
        }
        T value{};
        fields(*this, value);
    }

    std::string text_;
};

inline std::uint64_t schema() {
    SchemaText schema;
    const auto block = [&schema](auto&... values) {
        schema.names(";");
        schema(values...);
    };
    BattleSetup setup;
    Catalog catalog;
    Body body;
    Mind mind;
    RecordedFrame frame;
    block(setup, catalog);
    each_fighter_block(body, mind, block);
    common_block(frame, block);
    Digest digest;
    digest.all(schema.text(), whole_frame_every);
    return digest.value();
}

// --- Сжатие ---

inline void put_varint(Bytes& out, std::size_t value) {
    for (; value >= 0x80; value >>= 7) out.push_back(static_cast<std::uint8_t>(value | 0x80));
    out.push_back(static_cast<std::uint8_t>(value));
}

inline std::size_t get_varint(std::span<const std::uint8_t>& in) {
    std::uint64_t value = 0;
    for (unsigned shift = 0; shift < 35; shift += 7) {
        if (in.empty()) break;
        const std::uint8_t byte = in.front();
        in = in.subspan(1);
        value |= std::uint64_t{byte & 0x7fu} << shift;
        if (byte < 0x80) return static_cast<std::size_t>(value);
    }
    throw std::runtime_error("данные не разобрать");
}

// Дописывает в out разницу now с before. Ничего не изменилось: один нулевой байт, так бывает чаще всего.
// Иначе длина now плюс один, затем пары «сколько байтов не изменилось»,
// «сколько изменилось» и сами изменившиеся байты, сложенные с прежними по XOR.
// Чего в before нет, то считается нулём.
inline void pack(const Bytes& before, const Bytes& now, Bytes& out) {
    const auto changed = [&](std::size_t i) -> std::uint8_t {
        return static_cast<std::uint8_t>(now[i] ^ (i < before.size() ? before[i] : 0u));
    };
    if (now == before) {
        out.push_back(0);
        return;
    }
    put_varint(out, now.size() + 1);
    std::size_t at = 0;
    while (at < now.size()) {
        std::size_t start = at;
        while (start < now.size() && changed(start) == 0) ++start;
        // Один или два нуля внутри изменений дешевле записать, чем начинать новую пару.
        std::size_t end = start;
        for (std::size_t i = start; i < now.size() && i < end + 3; ++i) {
            if (changed(i) != 0) end = i + 1;
        }
        put_varint(out, start - at);
        put_varint(out, end - start);
        for (std::size_t i = start; i < end; ++i) out.push_back(changed(i));
        at = end;
    }
}

// Обратное к pack: превращает прежний блок в новый и сдвигает in за прочитанное.
inline void unpack(std::span<const std::uint8_t>& in, Bytes& block) {
    const std::size_t size_plus_one = get_varint(in);
    if (size_plus_one == 0) return;
    const std::size_t size = size_plus_one - 1;
    block.resize(size);
    std::size_t at = 0;
    while (at < size) {
        const std::size_t same = get_varint(in);
        const std::size_t count = get_varint(in);
        if (same + count == 0 || same + count > size - at || count > in.size()) {
            throw std::runtime_error("данные не разобрать");
        }
        at += same;
        for (std::size_t i = 0; i < count; ++i) block[at + i] ^= in[i];
        at += count;
        in = in.subspan(count);
    }
}

// --- Куски файла ---

struct ChunkHeader {
    ChunkKind kind = ChunkKind::End;
    std::uint32_t number = 0;  // Frame: номер шага. End: сколько всего шагов
    std::uint32_t size = 0;
    std::uint32_t hash = 0;  // содержимого
    std::uint32_t self_check = 0;

    std::uint32_t expected_self_check() const {
        Digest digest;
        digest.all(kind, number, size, hash);
        return static_cast<std::uint32_t>(digest.value());
    }
};
inline constexpr std::size_t chunk_header_size = 20;
inline constexpr std::size_t file_header_size = 8 + 4 + 8;

inline std::uint32_t chunk_hash(std::span<const std::uint8_t> bytes) {
    Digest digest;
    std::size_t i = 0;
    for (; i + 8 <= bytes.size(); i += 8) {
        std::uint64_t word = 0;
        for (std::size_t k = 0; k < 8; ++k) word |= std::uint64_t{bytes[i + k]} << (8 * k);
        digest.bits(word);
    }
    for (; i < bytes.size(); ++i) digest.bits(bytes[i]);
    return static_cast<std::uint32_t>(digest.value() ^ (digest.value() >> 32));
}

}  // namespace callsign::record_format
