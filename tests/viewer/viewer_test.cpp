#include "callsign/viewer/viewer.hpp"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <limits>
#include <sstream>
#include <string>
#include <utility>

#include "../loop/lively_parts.hpp"
#include "../support/temp_folder.hpp"
#include "callsign/loop/battle.hpp"
#include "doctest/doctest.h"
#include "sample_battle.hpp"

using namespace callsign;
using viewer::Film;
using viewer::Happening;

namespace {

// Файл в собственной временной папке, которая убирается за собой.
struct TempFile {
    support::TempFolder folder;
    std::filesystem::path path = folder.path / "battle";
};

void record_lively(const std::filesystem::path& file, double seconds) {
    Parts parts = lively::make_parts();
    parts.journal = make_journal(file);
    Battle battle(lively::make_setup(16, 3), std::move(parts), lively::make_catalog(), {});
    battle.run_seconds(seconds);
    battle.finish();
}

const viewer::Row& at(const viewer::Track& track, Tick tick) {
    const auto after = std::upper_bound(track.rows.begin(), track.rows.end(), tick, [](Tick t, const viewer::Row& r) { return t < r[0]; });
    REQUIRE(after != track.rows.begin());
    return *(after - 1);
}
template <class Item>
const Item* last(const std::vector<Item>& items, Tick tick) {
    const auto after = std::upper_bound(items.begin(), items.end(), tick, [](Tick t, const Item& i) { return t < i.tick; });
    return after == items.begin() ? nullptr : &*(after - 1);
}
bool close(std::int64_t rounded, float value, double scale) {
    return std::abs(static_cast<double>(rounded) - static_cast<double>(value) * scale) <= 0.51;
}

template <class EventBody>
std::ptrdiff_t count(const RecordedFrame& frame) {
    return std::count_if(frame.events.begin(), frame.events.end(), [](const Event& e) { return std::holds_alternative<EventBody>(e.body); });
}

std::string page_of(const Film& film) {
    std::ostringstream out;
    viewer::write_page(film, out);
    return out.str();
}

}  // namespace

TEST_CASE("на странице то же, что в записи, на каждом шаге у каждого бойца") {
    TempFile file;
    record_lively(file.path, 20.0);
    const auto record = open_record(file.path);
    const Film film = viewer::collect_film(*record);
    CHECK(film.state == RecordState::Complete);
    REQUIRE(film.last_tick == 400);

    std::ptrdiff_t shots = 0, misses = 0, hits = 0, flights = 0;
    std::size_t decisions = 0;
    for (std::size_t n = 0; n < record->frame_count(); ++n) {
        const RecordedFrame frame = record->read(n);
        const Tick tick = frame.clock.tick;
        CAPTURE(tick);
        shots += count<ShotFired>(frame);
        misses += count<NearMiss>(frame);
        hits += count<Hit>(frame);
        flights += static_cast<std::ptrdiff_t>(frame.projectiles.size());
        decisions += frame.decisions.size();
        for (std::size_t i = 0; i < frame.bodies.size(); ++i) {
            CAPTURE(i);
            const viewer::FighterFilm& seen = film.fighters[i];
            const Body& body = frame.bodies[i];
            const Mind& mind = frame.minds[i];
            const viewer::Row& place = at(seen.body, tick);
            const viewer::Row& state = at(seen.state, tick);
            const viewer::Activity* activity = last(seen.activity, tick);
            const viewer::Wounds* wounds = last(seen.wounds, tick);
            REQUIRE(activity != nullptr);
            const bool same_body = close(place[1], body.pose.position.x, 100) && close(place[2], body.pose.position.y, 100) &&
                                   place[5] == static_cast<int>(body.pose.stance) && place[7] == static_cast<int>(body.condition);
            const bool same_mind = close(state[1], mind.state.suppression, 100) && close(state[2], mind.state.fear, 100) &&
                                   close(state[6], mind.state.blood_loss, 100) && activity->phase == mind.activity.phase &&
                                   activity->action.kind == mind.activity.action.kind &&
                                   activity->action.target == mind.activity.action.target &&
                                   (wounds ? wounds->wounds.size() : 0) == mind.state.wounds.size();
            CHECK(same_body);
            CHECK(same_mind);

            // Главное: почему он делает то, что делает.
            const viewer::Choice* choice = last(seen.choices, tick);
            REQUIRE((choice == nullptr) == (mind.decided_at < 0));
            if (choice) {
                CHECK(choice->tick == mind.decided_at);
                CHECK(film.texts[choice->chosen.text] == mind.reason.text);
                CHECK(choice->chosen.arguments.size() == mind.reason.arguments.size());
            }
        }
        for (const DecisionRecord& d : frame.decisions) {
            const viewer::Choice* choice = last(film.fighters[d.fighter.value].choices, tick);
            REQUIRE(choice != nullptr);
            REQUIRE(choice->rejected.size() == d.decision.rejected.size());
            CHECK(film.texts[choice->rejected[0].text] == d.decision.rejected[0].reason.text);
            CHECK(choice->rejected[0].arguments[0].weight == d.decision.rejected[0].reason.arguments[0].weight);
            const viewer::Known* known = last(film.fighters[d.fighter.value].known, tick);
            const auto& contacts = frame.minds[d.fighter.value].knowledge.contacts;
            REQUIRE((known ? known->contacts.size() : 0) == contacts.size());
            for (std::size_t k = 0; k < contacts.size(); ++k) {
                const bool same = close(known->contacts[k][2], contacts[k].last_position.x, 100) &&
                                  close(known->contacts[k][5], contacts[k].confidence, 100) &&
                                  known->contacts[k][6] == contacts[k].last_noticed;
                CHECK(same);
            }
        }
    }
    const auto marks = [&](Happening kind) {
        return std::count_if(film.marks.begin(), film.marks.end(), [&](const viewer::Mark& m) { return m.kind == kind; });
    };
    REQUIRE(shots > 0);
    REQUIRE(hits > 0);
    CHECK(marks(Happening::Shot) == shots);
    CHECK(marks(Happening::NearMiss) == misses);
    CHECK(marks(Happening::Hit) == hits);
    CHECK(static_cast<std::ptrdiff_t>(film.flights.size()) == flights);
    std::size_t choices = 0;
    for (const auto& f : film.fighters) choices += f.choices.size();
    CHECK(choices == decisions);
}

TEST_CASE("оборванная и испорченная запись показываются до места обрыва") {
    TempFile file;
    record_lively(file.path, 5.0);
    const auto size = std::filesystem::file_size(file.path);

    SUBCASE("оборвана") {
        std::filesystem::resize_file(file.path, size * 2 / 3);
        const Film film = viewer::collect_film(*open_record(file.path));
        CHECK(film.state == RecordState::Torn);
        CHECK(film.last_tick > 10);
        CHECK(film.last_tick < 100);
    }
    SUBCASE("испорчена посередине") {
        {
            std::fstream bytes(file.path, std::ios::in | std::ios::out | std::ios::binary);
            bytes.seekp(static_cast<std::streamoff>(size * 2 / 3));
            bytes << "испорчено";
        }
        const Film film = viewer::collect_film(*open_record(file.path));
        CHECK(film.state == RecordState::Damaged);
        CHECK(film.last_tick > 10);
        CHECK(film.last_tick < 100);
        CHECK(page_of(film).find("\"state\":\"damaged\"") != std::string::npos);
    }
}

TEST_CASE("любой текст и любая оценка не ломают страницу") {
    TempFile file;
    record_lively(file.path, 1.0);
    Film film = viewer::collect_film(*open_record(file.path), "пометка \"в кавычках\"", "имя.battle");
    film.texts.at(0) = "конец </script><b>\n\\";
    REQUIRE_FALSE(film.fighters[0].choices.empty());
    const std::string page = page_of(film);
    CHECK(page.find("конец \\u003c/script>\\u003cb>\\u000a\\\\\"") != std::string::npos);
    CHECK(page.find("пометка \\\"в кавычках\\\"") != std::string::npos);
    CHECK(page.find("\"file\":\"имя.battle\"") != std::string::npos);
    CHECK(page.find("/*") == std::string::npos);  // все места страницы заполнены
}

TEST_CASE("ошибочные числа и ошибки бойца доходят до страницы") {
    constexpr float nan = std::numeric_limits<float>::quiet_NaN();
    constexpr float inf = std::numeric_limits<float>::infinity();
    // Одно решение и одно знание, записанные журналом: так проверен весь путь, а не только последняя часть.
    TempFile file;
    BattleSetup setup = lively::make_setup(2, 1);
    Body body{{0}, Side::Ours, {}, {}, Condition::Active, {}, false};
    Body other{{1}, Side::Theirs, {}, {}, Condition::Active, {}, false};
    Mind mind;
    mind.state.fear = nan;
    mind.state.suppression = inf;
    Contact contact;
    contact.subject = FighterId{1};
    contact.side = Side::Ours;
    contact.condition = Condition::Dead;
    contact.stance = Stance::Crouching;
    mind.knowledge.contacts.push_back(contact);
    Threat threat;
    threat.time_to_react_s = 2.5f;
    threat.saved_by = std::vector<Protection>(1, Protection::Trench);
    mind.knowledge.threats.push_back(threat);
    Decision decision;
    decision.score = nan;
    decision.rejected = {{{}, inf, {"а", {}}}, {{}, -inf, {"б", {}}}};
    decision.rejected[0].action.target_stance = Stance::Prone;
    {
        const auto journal = make_journal(file.path);
        journal->begin(setup, lively::make_catalog());
        const Body bodies[] = {body, other};
        const Mind minds[] = {mind, Mind{}};
        const DecisionRecord decisions[] = {{{0}, decision}};
        journal->record({Clock{}, bodies, minds, {}, {}, decisions});
        journal->finish();
    }
    const Film film = viewer::collect_film(*open_record(file.path));
    const std::string page = page_of(film);
    CHECK(page.find("\"choices\":[[0,[0,0,0,0,1,2000000000000000,0,[],-1],[[0,0,0,0,1,3000000000000000,1,[],2],"
                    "[0,0,0,0,1,-3000000000000000,2,[],-1]]]]") != std::string::npos);
    CHECK(film.fighters[0].state.rows.at(0)[1] == 3000000000000000);
    CHECK(film.fighters[0].state.rows.at(0)[2] == 2000000000000000);
    CHECK(page.find("\"known\":[[0,[[1,0,0,0,0,0,0,2,1]],[[-1,0,0,0,0,25,0,2,4000000000000000,4000000000000000]]]]") != std::string::npos);
}

TEST_CASE("приказ на странице тот же, что у бойца в голове, с командиром и причиной; неуслышанный отмечен отдельно") {
    TempFile file;
    sample::play_sample_battle(CALLSIGN_DATA_DIR, make_journal(file.path));
    const auto record = open_record(file.path);
    const Film film = viewer::collect_film(*record);
    std::ptrdiff_t heard = 0, unheard = 0;
    for (std::size_t n = 0; n + 1 < record->frame_count(); ++n) {
        const RecordedFrame frame = record->read(n);
        for (const Event& event : frame.events) {
            const auto* given = std::get_if<OrderGiven>(&event.body);
            if (!given) continue;
            const Tick next = frame.clock.tick + 1;
            CAPTURE(next);
            const Order mind = record->read(n + 1).minds[given->target.value].order;
            const viewer::Row& seen = at(film.fighters[given->target.value].order, next);
            CHECK(seen[1] == static_cast<int>(mind.kind));
            CHECK(close(seen[2], mind.place.x, 100));
            // В учебном бое каждый приказ новый, поэтому по голове бойца видно, услышал ли он.
            if (mind.kind == given->order.kind && mind.place == given->order.place) {
                ++heard;
                CHECK(seen[6] == event.cause->value);
                CHECK(seen[7] == static_cast<int>(given->reason));
            } else {
                ++unheard;
                CHECK(std::ranges::count_if(film.marks, [&](const viewer::Mark& m) {
                    return m.kind == Happening::Unheard && m.tick == frame.clock.tick && m.target == given->target;
                }) == 1);
            }
        }
    }
    CHECK(heard == 11);
    CHECK(unheard == 2);
    CHECK(std::ranges::count(film.marks, Happening::Unheard, &viewer::Mark::kind) == unheard);
}

TEST_CASE("учебный бой: у каждого решения есть причина и отвергнутый вариант") {
    TempFile file;
    sample::play_sample_battle(CALLSIGN_DATA_DIR, make_journal(file.path));
    const auto record = open_record(file.path);
    CHECK(unexplained_decisions(*record).empty());
    const Film film = viewer::collect_film(*record, std::string(sample::note));
    CHECK(film.fighters.size() == 8);
    CHECK(film.note.starts_with("Учебная запись"));
    CHECK(static_cast<double>(film.last_tick) == sample::battle_seconds * 20);
}
