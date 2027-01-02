#include <cmath>
#include <functional>
#include <stdexcept>

#include "callsign/loop/battle.hpp"
#include "doctest/doctest.h"
#include "lively_parts.hpp"

using namespace callsign;

namespace {

using Script = std::function<std::vector<ReportGiven>(const CommandInput&)>;

struct TalkingSquad final : SquadPart {
    Script script;
    explicit TalkingSquad(Script s) : script(std::move(s)) {}
    CommandResult command(const CommandInput& in) const override { return {{}, {}, script(in)}; }
};

// Что дошло до зрения и слуха каждого бойца.
struct Ears final : Perception {
    std::function<void(FighterId, Tick, const ReportGiven&)> heard;
    explicit Ears(decltype(heard) h) : heard(std::move(h)) {}
    std::vector<Percept> observe(const PerceptionInput& in) const override {
        for (const EventBody& event : in.own_events) {
            if (const auto* given = std::get_if<ReportGiven>(&event)) heard(in.self.id, in.clock.tick, *given);
        }
        return {};
    }
};

struct Still final : Actions {
    ActionResult advance(const ActionInput& in) const override { return {in.self.pose, in.self.loadout, in.progress, {}, {}}; }
};

ReportGiven report_from(const CommandInput& in, FighterId target) {
    return {target, in.self.id, ReportKind::Enemy, {50, 90, 0}, 7.0f, 0.6f, std::nullopt, in.self.pose.position, 50.0f};
}

// Боец 0 командир, остальные стоят от него на расстояниях places.
Battle battle_with(std::vector<float> places, Script script, decltype(Ears::heard) heard, Condition commander = Condition::Active) {
    BattleSetup setup;
    setup.squads.push_back({});
    places.insert(places.begin(), 0.0f);
    for (std::uint32_t i = 0; i < places.size(); ++i) {
        FighterSpec fighter;
        fighter.pose.position = {places[i], 0, 0};
        setup.fighters.push_back(fighter);
        setup.squads[0].members.push_back({i});
    }
    setup.fighters[0].state.condition = commander;
    Parts parts = lively::make_parts();
    parts.squad = std::make_unique<TalkingSquad>(std::move(script));
    parts.actions = std::make_unique<Still>();
    parts.perception = std::make_unique<Ears>(std::move(heard));
    return {std::move(setup), std::move(parts), lively::make_catalog(), {}};
}

std::vector<ReportGiven> to_commander(const CommandInput& in) {
    return in.self.id == FighterId{0} || in.clock.tick > 20 ? std::vector<ReportGiven>{} : std::vector{report_from(in, {0})};
}

}  // namespace

TEST_CASE("доклад доходит на следующем шаге только до командира и только с расстояния голоса") {
    std::vector<std::pair<FighterId, Tick>> heard;
    std::vector<std::pair<FighterId, Tick>> said;
    Battle battle = battle_with({50.0f, 50.5f, 10.0f}, to_commander, [&](FighterId who, Tick tick, const ReportGiven& given) {
        CHECK(who == FighterId{0});
        CHECK(given.place_error_m == 7.0f);
        heard.emplace_back(given.speaker, tick);
    });
    for (int i = 0; i < 30; ++i) {
        battle.step();
        for (const Event& event : battle.events()) {
            if (const auto* given = std::get_if<ReportGiven>(&event.body)) {
                CHECK(event.cause == given->speaker);
                if (given->speaker != FighterId{2}) said.emplace_back(given->speaker, battle.clock().tick + 1);
            }
        }
    }
    CHECK(said.size() == 2);
    CHECK(heard == said);
}

TEST_CASE("командир без сознания или убит доклада не слышит") {
    for (const Condition condition : {Condition::Incapacitated, Condition::Dead}) {
        int heard = 0;
        battle_with({10.0f}, to_commander, [&](FighterId, Tick, const ReportGiven&) { ++heard; }, condition).run_seconds(2.0);
        CHECK(heard == 0);
    }
}

TEST_CASE("неверный доклад останавливает бой") {
    const auto play = [](std::function<void(ReportGiven&)> spoil) {
        battle_with({10.0f}, [&](const CommandInput& in) {
            std::vector<ReportGiven> reports = to_commander(in);
            for (ReportGiven& given : reports) spoil(given);
            return reports;
        }, [](FighterId, Tick, const ReportGiven&) {}).run_seconds(2.0);
    };
    CHECK_NOTHROW(play([](ReportGiven&) {}));
    CHECK_THROWS_AS(play([](ReportGiven& r) { r.target = {9}; }), std::logic_error);
    CHECK_THROWS_AS(play([](ReportGiven& r) { r.target = r.speaker; }), std::logic_error);
    CHECK_THROWS_AS(play([](ReportGiven& r) { r.speaker = {0}; }), std::logic_error);
    CHECK_THROWS_AS(play([](ReportGiven& r) { r.place.x = NAN; }), std::logic_error);
    CHECK_THROWS_AS(play([](ReportGiven& r) { r.moved_from = Vec3{NAN, 0, 0}; }), std::logic_error);
    CHECK_THROWS_AS(play([](ReportGiven& r) { r.place_error_m = INFINITY; }), std::logic_error);
}
