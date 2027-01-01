#include "callsign/ballistics/ballistics.hpp"
#include "callsign/journal/stub.hpp"
#include "callsign/knowledge/stub.hpp"
#include "callsign/loop/battle.hpp"
#include "callsign/perception/stub.hpp"
#include "callsign/state/stub.hpp"
#include "yard.hpp"

using namespace yard;

namespace {

// Решает по списку: закончил одно, берётся за следующее. Последнее повторяет.
struct Plan final : DecisionPart {
    std::vector<Action> list;
    Decision decide(const DecisionInput& in) const override {
        Decision d;
        d.reason.text = "по списку";
        d.keep_current = in.activity.phase == ActionPhase::Running;
        if (d.keep_current) return d;
        std::size_t next = 0;
        if (in.activity.elapsed_s > 0.0f) {
            while (next < list.size() && list[next].kind != in.activity.action.kind) ++next;
            ++next;
        }
        d.action = list[std::min(next, list.size() - 1)];
        return d;
    }
};

struct Outcome {
    std::uint64_t digest = 0;
    Body body;
    int shots = 0, explosions = 0, bandaged = 0, reloads = 0;
};

Outcome fight(unsigned threads, Side side = Side::Ours) {
    BattleSetup setup;
    setup.seed = 3;
    setup.map = trench_map();
    FighterSpec one;
    one.side = side;
    one.pose = {kPost, kNorth, Stance::Crouching, false};
    one.loadout = {weapon("АК-74"), 30, 60, weapon("Ф-1"), 1, 1};
    one.state.wounds = {{BodyRegion::Arm, 0.2f, 0.2f}};
    setup.fighters = {one};

    Parts parts;
    parts.terrain = make_terrain(setup.map);
    parts.navigation = std::make_unique<Guide>();
    parts.perception = make_stub_perception();
    parts.knowledge = make_stub_knowledge();
    parts.state = make_stub_state();
    auto plan = std::make_unique<Plan>();
    plan->list = {{ActionKind::Peek, {50, 60, 0}, {}},         {ActionKind::Shoot, {50, 60, 0}, {}}, {ActionKind::Reload, {}, {}},
                  {ActionKind::ThrowGrenade, {50, 45, 0}, {}}, {ActionKind::BandageSelf, {}, {}},    {ActionKind::MoveTo, {55, 20.5f, 0}, Stance::Crouching},
                  {ActionKind::Wait, {}, {}}};
    parts.decision = std::move(plan);
    parts.actions = make_actions(*parts.terrain, *parts.navigation, catalog(), numbers());
    parts.ballistics = make_ballistics(
        *parts.terrain, catalog(), make_data()->load_parameters(std::filesystem::path(CALLSIGN_DATA_DIR) / "ballistics" / "numbers.toml"));
    parts.journal = make_stub_journal();
    LoopSettings settings;
    settings.threads = threads;
    Battle battle(setup, std::move(parts), catalog(), settings);
    Outcome outcome;
    for (int i = 0; i < 90 * 20; ++i) {
        battle.step();
        for (const Event& e : battle.events()) {
            outcome.shots += std::holds_alternative<ShotFired>(e.body) ? 1 : 0;
            outcome.explosions += std::holds_alternative<Explosion>(e.body) ? 1 : 0;
            outcome.bandaged += std::holds_alternative<SelfAid>(e.body) ? 1 : 0;
            const auto* sound = std::get_if<Sound>(&e.body);
            outcome.reloads += sound && sound->kind == SoundKind::Reload ? 1 : 0;
            if (const auto* burst = std::get_if<Explosion>(&e.body)) CHECK(length(burst->position - Vec3{50, 45, 0}) < 10.0f);
        }
    }
    outcome.digest = battle.digest();
    outcome.body = battle.bodies()[0];
    return outcome;
}

}  // namespace

TEST_CASE("в настоящем цикле боец делает всё по очереди, и бой повторяется в одном и четырёх потоках") {
    const Outcome one = fight(1), four = fight(4);
    CHECK(one.digest == four.digest);
    CHECK(one.shots > 0);
    CHECK(one.reloads == 1);
    CHECK(one.explosions == 1);
    CHECK(one.bandaged == 1);
    CHECK(one.body.loadout.rounds_loaded + one.body.loadout.rounds_spare == 90 - one.shots);
    CHECK(one.body.loadout.rounds_loaded == 30);
    CHECK(one.body.loadout.grenades == 0);
    CHECK(one.body.loadout.bandages == 0);
    CHECK(one.body.pose.position == Vec3{55, 20.5f, -1.1f});
    CHECK(one.body.pose.stance == Stance::Crouching);
}

TEST_CASE("боец противника действует точно так же, как свой") {
    const Outcome ours = fight(1), theirs = fight(1, Side::Theirs);
    CHECK(theirs.body.side == Side::Theirs);
    CHECK(theirs.body.pose.position == ours.body.pose.position);
    CHECK(theirs.body.pose.facing_rad == ours.body.pose.facing_rad);
    CHECK(theirs.body.loadout.rounds_spare == ours.body.loadout.rounds_spare);
    CHECK(theirs.shots == ours.shots);
    CHECK(theirs.explosions == ours.explosions);
    CHECK(theirs.bandaged == ours.bandaged);
}
