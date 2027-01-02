#include "callsign/app/assemble.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>
#include <optional>
#include <string>
#include <vector>

#include "callsign/actions/actions.hpp"
#include "callsign/ballistics/ballistics.hpp"
#include "callsign/data/loader.hpp"
#include "callsign/decision/decision.hpp"
#include "callsign/decision/stub.hpp"
#include "callsign/journal/journal.hpp"
#include "callsign/knowledge/knowledge.hpp"
#include "callsign/knowledge/stub.hpp"
#include "callsign/navigation/navigation.hpp"
#include "callsign/navigation/stub.hpp"
#include "callsign/perception/perception.hpp"
#include "callsign/perception/stub.hpp"
#include "callsign/squad/stub.hpp"
#include "callsign/state/state.hpp"
#include "callsign/state/stub.hpp"
#include "callsign/terrain/terrain.hpp"

namespace callsign {
namespace {

void add_group(BattleSetup& setup, std::uint32_t count, Side side, float first_row_m, float row_step_m, float facing_rad) {
    constexpr std::uint32_t in_row = 24;
    for (std::uint32_t i = 0; i < count; ++i) {
        FighterSpec fighter;
        fighter.name = (side == Side::Ours ? "свой " : "чужой ") + std::to_string(i + 1);
        fighter.side = side;
        fighter.pose.position = {4.0f + 4.0f * static_cast<float>(i % in_row),
                                 first_row_m + row_step_m * static_cast<float>(i / in_row), 0.0f};
        fighter.pose.facing_rad = facing_rad;
        setup.fighters.push_back(fighter);
    }
}

// Числа одной части: data/<часть>/numbers.toml. Без папки данных таблица пустая.
ParameterTable part_numbers(const AssemblyInput& input, const char* part) {
    if (input.data_dir.empty()) return {};
    return make_data()->load_parameters(input.data_dir / part / "numbers.toml");
}

}  // namespace

// Приняли часть: заменить её строку на настоящую, остальные не трогать.
std::unique_ptr<DataLoader> make_data_loader() { return make_data(); }

Parts assemble_parts(const AssemblyInput& input) {
    Parts parts;
    parts.terrain = make_terrain(input.map);
    // Без папки данных нет размеров тела: путь тогда прямая линия, укрытий нет.
    parts.navigation = input.data_dir.empty()
                           ? make_stub_navigation()
                           : make_navigation(input.map, *parts.terrain, input.catalog.body, part_numbers(input, "navigation"));
    // Без папки данных нет ни чисел, ни размеров тела: смотреть и слушать нечем.
    parts.perception = input.data_dir.empty()
                           ? make_stub_perception()
                           : make_perception(*parts.terrain, input.catalog.body, part_numbers(input, "perception"));
    // И помнить тогда нечем: боец знает только то, что задано до боя.
    parts.knowledge = input.data_dir.empty() ? make_stub_knowledge() : make_knowledge(input.catalog, part_numbers(input, "knowledge"));
    // Без папки данных у состояния нет чисел, тогда оно не меняется.
    parts.state = input.data_dir.empty() ? make_stub_state() : make_state(input.catalog, part_numbers(input, "state"));
    // Без папки данных нет чисел, взвешивать нечем: боец только ждёт.
    parts.decision = input.data_dir.empty() ? make_stub_decision() : make_decision(input.catalog, part_numbers(input, "decision"));
    parts.squad = make_stub_squad();
    // Навигация стоит раньше: действия на неё ссылаются. Без папки данных нет чисел, и боец только ждёт.
    parts.actions = make_actions(*parts.terrain, *parts.navigation, input.catalog, part_numbers(input, "actions"));
    parts.ballistics = make_ballistics(*parts.terrain, input.catalog, part_numbers(input, "ballistics"));
    parts.journal = make_journal(input.record_file);
    return parts;
}

namespace {

Vec3 middle(const std::vector<Vec3>& places) {
    Vec3 sum;
    for (const Vec3& place : places) sum = sum + place;
    return sum * (1.0f / static_cast<float>(places.size()));
}

// Перед боем каждому говорят, откуда ждать врага и где другие группы своих. Сторону называют по восьми сторонам света,
// поэтому настоящих мест врага боец отсюда не узнаёт. Кому уже сказали, остаётся как было.
void brief(BattleSetup& setup, std::size_t squad_size) {
    std::array<std::vector<Vec3>, 2> stand;
    std::array<std::vector<std::vector<Vec3>>, 2> groups;  // на каждую группу: где стоит и куда послана
    std::array<std::vector<FighterSpec*>, 2> people;
    for (FighterSpec& fighter : setup.fighters) {
        const auto side = static_cast<std::size_t>(fighter.side);
        stand[side].push_back(fighter.pose.position);
        people[side].push_back(&fighter);
    }
    if (stand[0].empty() || stand[1].empty()) return;
    for (std::size_t side = 0; side < 2; ++side) {
        for (std::size_t first = 0; first < people[side].size(); first += squad_size) {
            std::vector<Vec3> here, sent;
            for (std::size_t i = first; i < std::min(first + squad_size, people[side].size()); ++i) {
                here.push_back(people[side][i]->pose.position);
                if (people[side][i]->order.kind != OrderKind::None) sent.push_back(people[side][i]->order.place);
            }
            groups[side].push_back({middle(here)});
            if (!sent.empty()) groups[side].back().push_back(middle(sent));
        }
        const Vec3 way = middle(stand[1 - side]) - middle(stand[side]);
        const float eighth = std::numbers::pi_v<float> / 4.0f;
        const float turn = std::round(std::atan2(way.y, way.x) / eighth) * eighth;
        for (std::size_t i = 0; i < people[side].size(); ++i) {
            std::optional<Briefing>& told = people[side][i]->knowledge.briefing;
            if (told) continue;
            told = Briefing{{std::cos(turn), std::sin(turn), 0.0f}, {}};
            for (std::size_t group = 0; group < groups[side].size(); ++group) {
                if (group != i / squad_size) told->own_places.insert(told->own_places.end(), groups[side][group].begin(), groups[side][group].end());
            }
        }
    }
}

}  // namespace

void introduce_squads(BattleSetup& setup, std::size_t squad_size) {
    constexpr float place_error_m = 1.0f;  // временное: где стоят, показали до боя, шаг влево, шаг вправо
    if (squad_size == 0) return;
    brief(setup, squad_size);
    for (const Side side : {Side::Ours, Side::Theirs}) {
        std::vector<std::uint32_t> people;
        for (std::uint32_t i = 0; i < setup.fighters.size(); ++i) {
            if (setup.fighters[i].side == side) people.push_back(i);
        }
        for (std::size_t me = 0; me < people.size(); ++me) {
            Knowledge& known = setup.fighters[people[me]].knowledge;
            const std::size_t first = me / squad_size * squad_size;
            for (std::size_t other = first; other < std::min(first + squad_size, people.size()); ++other) {
                const FighterId id{people[other]};
                const bool already = std::any_of(known.contacts.begin(), known.contacts.end(), [&](const Contact& c) { return c.subject == id; });
                if (other == me || already) continue;
                const Pose& pose = setup.fighters[id.value].pose;
                Contact comrade;
                comrade.id = known.next_contact_id++;
                comrade.subject = id;
                comrade.side = side;
                comrade.last_position = pose.position;
                comrade.position_error_m = place_error_m;
                comrade.confidence = 1.0f;
                comrade.condition = Condition::Active;
                comrade.stance = pose.stance;
                known.contacts.push_back(comrade);
            }
        }
    }
}

BattleSetup make_empty_battle(std::uint32_t ours, std::uint32_t theirs, std::uint64_t seed) {
    constexpr float half_pi = 1.57079633f;
    BattleSetup setup;
    setup.seed = seed;
    setup.map = make_flat_map(100.0f, 100.0f);
    // Ряды сжимаются, чтобы любое число бойцов поместилось в свою половину карты.
    const auto step = [](std::uint32_t count) { return 40.0f / static_cast<float>(count / 24 + 1); };
    add_group(setup, ours, Side::Ours, 5.0f, step(ours), half_pi);
    add_group(setup, theirs, Side::Theirs, 95.0f, -step(theirs), -half_pi);
    introduce_squads(setup);
    return setup;
}

}  // namespace callsign
