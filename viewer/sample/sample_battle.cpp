#include "sample_battle.hpp"

#include <stdexcept>
#include <string>
#include <utility>

#include "callsign/data/loader.hpp"
#include "callsign/loop/battle.hpp"
#include "callsign/terrain/terrain.hpp"
#include "sample_parts.hpp"

namespace callsign::sample {
namespace {

using A = Argument;
constexpr float west = 3.14f;

class Stage {
public:
    explicit Stage(const std::filesystem::path& data_dir) {
        const auto loader = make_data();
        catalog = loader->load_catalog(data_dir);
        setup.seed = 7;
        setup.map = loader->load_map(data_dir / "maps/prototype.toml");
        setup.environment.light = 0.3f;
        land_ = make_terrain(setup.map);
    }

    WeaponId weapon(const std::string& name) const {
        for (std::uint32_t i = 0; i < catalog.weapons.size(); ++i) {
            if (catalog.weapons[i].name == name) return {i};
        }
        throw std::runtime_error("в каталоге нет оружия " + name);
    }
    Vec3 on_ground(Vec2 p) const { return {p.x, p.y, land_->height_at(p)}; }
    Vec3 chest(Vec2 p) const { return on_ground(p) + Vec3{0.0f, 0.0f, 1.0f}; }

    FighterId add(const std::string& name, Side side, Vec2 p, const std::string& gun, Character character, Order order) {
        FighterSpec f;
        f.name = name;
        f.side = side;
        f.pose = {on_ground(p), side == Side::Ours ? west : 0.0f, Stance::Standing, false};
        f.loadout = {weapon(gun), gun == "ПКМ" ? 100 : 12, 90, weapon("РГД-5"), 1, 1};
        f.character = character;
        f.order = order;
        setup.fighters.push_back(f);
        script.cues.emplace_back();
        return {static_cast<std::uint32_t>(setup.fighters.size() - 1)};
    }

    Catalog catalog;
    BattleSetup setup;
    Script script;

private:
    std::unique_ptr<Terrain> land_;
};

RejectedOption no(ActionKind kind, Vec3 target, float score, std::string why, std::vector<WeighedArgument> arguments) {
    return {{kind, target, Stance::Crouching}, score, {std::move(why), std::move(arguments)}};
}

// Расписание одного бойца, сверху вниз по времени.
class Lines {
public:
    Lines(Stage& stage, FighterId id) : stage_(stage), cues_(stage.script.cues[id.value]) {}

    Lines& wait(float at, Stance stance, std::string why, std::vector<WeighedArgument> arguments, RejectedOption other) {
        return add(at, {ActionKind::Wait, {}, stance}, std::move(why), std::move(arguments), std::move(other));
    }
    Lines& go(float at, std::vector<Vec2> route, float speed, Stance stance, std::string why,
              std::vector<WeighedArgument> arguments, RejectedOption other) {
        const Vec2 end = route.back();
        route.pop_back();
        add(at, {ActionKind::MoveTo, stage_.on_ground(end), stance}, std::move(why), std::move(arguments), std::move(other));
        cues_.back().route = std::move(route);
        cues_.back().speed_mps = speed;
        return *this;
    }
    Lines& aim(float at, ActionKind kind, Vec2 target, std::string why, std::vector<WeighedArgument> arguments,
               RejectedOption other, Stance stance = Stance::Standing) {
        const Vec3 point = kind == ActionKind::ThrowGrenade ? stage_.on_ground(target) : stage_.chest(target);
        return add(at, {kind, point, stance}, std::move(why), std::move(arguments), std::move(other));
    }
    Lines& own(float at, ActionKind kind, std::string why, std::vector<WeighedArgument> arguments, RejectedOption other) {
        return add(at, {kind, {}, Stance::Crouching}, std::move(why), std::move(arguments), std::move(other));
    }

private:
    Lines& add(float at, Action action, std::string why, std::vector<WeighedArgument> arguments, RejectedOption other) {
        Cue cue;
        cue.at_s = at;
        cue.action = action;
        cue.reason = {std::move(why), std::move(arguments)};
        cue.rejected = {std::move(other)};
        cues_.push_back(std::move(cue));
        return *this;
    }
    Stage& stage_;
    std::vector<Cue>& cues_;
};

// Сюжет придуман для показа просмотрщика: два дозора случайно встретились на краю поля.
// Он нарочно задевает всё, что страница умеет показать: ошибку бойца, рану, гранату, мину, свет, перезарядку.
void write_story(Stage& s) {
    const Order take{OrderKind::Take, s.on_ground({72, 13}), 8.0f, RiskLimit::Normal};
    const Order scout{OrderKind::Scout, s.on_ground({60, 12}), 12.0f, RiskLimit::SparePeople};
    const FighterId a = s.add("А", Side::Ours, {94, 12}, "АК-74", {0.8f, 0.7f, 0.6f, 0.5f, 0.5f, 0.4f}, take);
    const FighterId b = s.add("Б", Side::Ours, {96, 15}, "АК-74", {0.5f, 0.8f, 0.3f, 0.4f, 0.7f, 0.6f}, take);
    const FighterId c = s.add("В", Side::Ours, {92, 8}, "АК-74", {0.3f, 0.4f, 0.7f, 0.8f, 0.3f, 0.6f}, take);
    const FighterId d = s.add("Г", Side::Ours, {97, 10}, "СВД", {0.6f, 0.5f, 0.4f, 0.3f, 0.9f, 0.5f}, take);
    const Character plain;
    const FighterId e1 = s.add("Противник 1", Side::Theirs, {20, 21}, "ПКМ", plain, scout);
    const FighterId e2 = s.add("Противник 2", Side::Theirs, {23, 15}, "АК-74", plain, scout);
    const FighterId e3 = s.add("Противник 3", Side::Theirs, {22, 10}, "АК-74", plain, scout);
    const FighterId e4 = s.add("Противник 4", Side::Theirs, {18, 26}, "АК-74", plain, scout);

    // Командиры А и Противник 1. Решения бойцов расписаны отдельно, приказ их не меняет.
    s.setup.squads = {{{a, b, c, d}, take}, {{e1, e2, e3, e4}, scout}};
    const auto say = [&](float at, FighterId from, std::initializer_list<FighterId> targets, OrderKind kind, Vec2 place, OrderReason reason) {
        for (const FighterId target : targets) {
            s.script.orders.push_back({at, from, target, {kind, s.on_ground(place), 5.0f, RiskLimit::Normal}, reason});
        }
    };
    say(24, e1, {e2, e4}, OrderKind::Cover, {69, 15}, OrderReason::PinEnemy);
    say(26, e1, {e3}, OrderKind::Take, {49, 11}, OrderReason::EnemyQuiet);
    say(28, a, {b, d}, OrderKind::Cover, {38, 22}, OrderReason::PinEnemy);
    say(61, a, {b}, OrderKind::Take, {78, 14}, OrderReason::EnemyQuiet);
    say(61, a, {d}, OrderKind::Cover, {38, 22}, OrderReason::CoverBound);
    say(82, e1, {e2, e3, e4}, OrderKind::Withdraw, {20, 21}, OrderReason::None);
    say(90, a, {b, c, d}, OrderKind::Take, {72, 13}, OrderReason::NoEnemyKnown);

    const RejectedOption open_field = no(ActionKind::MoveTo, s.on_ground({50, 14}), 0.1f, "Посреди поля не спрятаться", {{A::Threat, -0.8f}});
    const RejectedOption stand_still = no(ActionKind::Wait, {}, 0.3f, "Стоять без дела опаснее", {{A::Threat, -0.4f}, {A::Order, -0.3f}});

    Lines(s, a)
        .go(0, {{69.9f, 15.2f}}, 1.5f, Stance::Standing, "Веду группу к старому ходу", {{A::Order, 0.8f}, {A::Cover, 0.3f}}, stand_still)
        .aim(19, ActionKind::Peek, {40, 15}, "В поле движение, проверяю", {{A::Knowledge, 0.5f}, {A::Character, 0.3f}},
             no(ActionKind::Shoot, s.chest({40, 15}), 0.3f, "Сначала надо понять, кто там", {{A::Knowledge, -0.5f}}))
        .aim(27, ActionKind::Shoot, {38, 22}, "Это чужие, отвечаю огнём", {{A::Threat, 0.6f}, {A::Order, 0.3f}, {A::Supplies, -0.1f}}, stand_still)
        .own(50, ActionKind::Reload, "Магазин пуст, меняю", {{A::Supplies, 0.9f}, {A::Threat, -0.2f}}, open_field)
        .aim(56, ActionKind::Shoot, {44, 17}, "Они ещё здесь, не даю подняться", {{A::Threat, 0.5f}, {A::Knowledge, 0.4f}}, stand_still)
        .go(92, {{64.3f, 8.6f}, {63.6f, 7.8f}}, 1.5f, Stance::Crouching, "Чужие ушли, иду посмотреть, как там В", {{A::Character, 0.6f}, {A::Knowledge, 0.4f}},
            no(ActionKind::MoveTo, s.on_ground({40, 15}), 0.2f, "Гнаться незачем: нужно занять место", {{A::Order, -0.7f}, {A::Character, 0.2f}}));
    Lines(s, b)
        .go(0, {{90, 20}}, 1.2f, Stance::Standing, "Встану в пустом окопе, прикрою остальных сзади", {{A::Order, 0.5f}, {A::Cover, 0.6f}}, open_field)
        .aim(22, ActionKind::Peek, {40, 20}, "Слежу за полем поверх края", {{A::Order, 0.5f}, {A::Cover, 0.3f}}, stand_still)
        .go(63, {{83, 15}, {78, 14}}, 2.5f, Stance::Crouching, "Мина упала близко, ухожу отсюда", {{A::Threat, 0.9f}, {A::Order, 0.2f}},
            no(ActionKind::Wait, {}, 0.4f, "Вторая может лечь прямо в окоп", {{A::Cover, 0.4f}, {A::Threat, -0.7f}}))
        .aim(70, ActionKind::Shoot, {34, 23}, "При свете их хорошо видно, стреляю", {{A::Knowledge, 0.8f}, {A::Order, 0.3f}, {A::Cover, -0.4f}}, stand_still, Stance::Prone)
        .aim(100, ActionKind::Peek, {30, 20}, "Больше никого, продолжаю следить", {{A::Order, 0.5f}}, open_field, Stance::Prone);
    Lines(s, c)
        .go(0, {{63.6f, 7.8f}}, 1.7f, Stance::Standing, "Иду первым, посмотрю, что в ходу", {{A::Character, 0.6f}, {A::Order, 0.4f}}, stand_still)
        .wait(17, Stance::Standing, "Впереди человек, похож на своего. Жду знака", {{A::Knowledge, 0.5f}, {A::Character, 0.3f}},
              no(ActionKind::Shoot, s.chest({44, 17}), 0.4f, "Вдруг это свой", {{A::Threat, 0.3f}, {A::Knowledge, -0.6f}}))
        .wait(26, Stance::Prone, "Он стреляет в меня! Вниз", {{A::Threat, 1.0f}, {A::Cover, 0.5f}}, open_field)
        .aim(32, ActionKind::Shoot, {44, 17}, "Теперь ясно, что чужой. Стреляю", {{A::Knowledge, 0.7f}, {A::Threat, 0.4f}, {A::State, -0.3f}}, stand_still)
        .own(42, ActionKind::BandageSelf, "Кровь заливает глаза, перевязываю голову", {{A::State, 0.9f}, {A::Cover, 0.3f}},
             no(ActionKind::Shoot, s.chest({44, 17}), 0.3f, "Ничего не вижу", {{A::State, -0.8f}, {A::Threat, 0.3f}}))
        .wait(60, Stance::Crouching, "Кружится голова, сижу и слушаю", {{A::State, 0.6f}, {A::Cover, 0.4f}}, open_field);
    Lines(s, d)
        .go(0, {{72, 14.5f}, {68.8f, 14.2f}}, 1.5f, Stance::Standing, "Иду за А, смотрю по сторонам", {{A::Order, 0.6f}, {A::Trust, 0.3f}}, stand_still)
        .wait(24, Stance::Crouching, "Патронов мало, жду верного выстрела", {{A::Supplies, 0.7f}, {A::Character, 0.3f}},
              no(ActionKind::Shoot, s.chest({38, 22}), 0.4f, "Далеко и мельком, промажу", {{A::Knowledge, -0.4f}, {A::Threat, 0.3f}}))
        .aim(47, ActionKind::ThrowGrenade, {49, 11}, "Один подполз близко, бросаю гранату", {{A::Threat, 0.7f}, {A::Knowledge, 0.5f}},
             no(ActionKind::Shoot, s.chest({49, 11}), 0.5f, "Он лежит, виден только край каски", {{A::Knowledge, -0.3f}}))
        .wait(50, Stance::Prone, "Сейчас взорвётся, прячусь", {{A::Threat, 0.8f}, {A::Cover, 0.4f}}, stand_still)
        .aim(66, ActionKind::Peek, {40, 18}, "Ищу, кто остался", {{A::Knowledge, 0.5f}, {A::Order, 0.3f}}, stand_still);

    const RejectedOption rush = no(ActionKind::MoveTo, s.on_ground({60, 12}), 0.3f, "До хода далеко, по дороге убьют", {{A::Order, 0.4f}, {A::Threat, -0.8f}});
    Lines(s, e1)
        .go(0, {{38, 22}}, 1.1f, Stance::Standing, "Идём через поле к ходу", {{A::Order, 0.7f}}, stand_still)
        .aim(25, ActionKind::Shoot, {69, 15}, "Лёг в воронку, прикрываю своих", {{A::Cover, 0.5f}, {A::Order, 0.5f}}, rush, Stance::Prone)
        .go(84, {{20, 21}}, 2.2f, Stance::Crouching, "Двоих потеряли. Отхожу", {{A::State, 0.5f}, {A::RiskLimit, 0.7f}, {A::Order, -0.3f}}, rush);
    Lines(s, e2)
        .go(0, {{44, 17}}, 1.1f, Stance::Standing, "Иду впереди, ищу проход", {{A::Order, 0.7f}}, stand_still)
        .aim(22, ActionKind::Shoot, {63.6f, 7.8f}, "Там чужой, и он меня не узнал. Стреляю", {{A::Threat, 0.5f}, {A::Knowledge, 0.6f}}, rush, Stance::Prone)
        .go(80, {{23, 15}}, 2.2f, Stance::Crouching, "Нас видно как днём, отхожу", {{A::Threat, 0.8f}, {A::RiskLimit, 0.5f}, {A::Order, -0.4f}}, rush);
    Lines(s, e3)
        .go(0, {{40, 10}}, 1.0f, Stance::Standing, "Иду справа от остальных", {{A::Order, 0.7f}}, stand_still)
        .go(28, {{49, 11}}, 0.6f, Stance::Prone, "Ползу ближе, пока они смотрят в другую сторону", {{A::Character, 0.5f}, {A::Order, 0.5f}, {A::Threat, -0.4f}}, rush);
    Lines(s, e4)
        .go(0, {{34, 23}}, 0.9f, Stance::Standing, "Замыкаю, смотрю назад", {{A::Order, 0.6f}}, stand_still)
        .aim(26, ActionKind::Shoot, {69, 15}, "Поддерживаю пулемёт", {{A::Order, 0.6f}, {A::Threat, 0.2f}}, rush, Stance::Crouching);

    const WeaponId mortar = s.weapon("82-мм миномёт");
    for (const Vec2 p : {Vec2{84, 27}, Vec2{91, 24}}) {
        const Vec3 place = s.on_ground(p);
        const float at = p.x < 90.0f ? 59.0f : 64.0f;
        s.setup.scripted_launches.push_back({static_cast<Tick>(at * 20.0f), {{}, mortar, place + Vec3{0, 30, 100}, place, 0.0f}});
    }
    s.setup.scripted_flares.push_back({static_cast<Tick>(68 * 20), {0}, {42, 20, 300}});
    s.script.mistakes.push_back({25.0f, c, e2});
    s.script.wounds.push_back({40.0f, c, e2, s.weapon("АК-74"), {BodyRegion::Head, 0.3f, 0.4f}});
    s.script.wounds.push_back({50.5f, e3, d, s.weapon("РГД-5"), {BodyRegion::Leg, 0.75f, 0.5f}});
    s.script.wounds.push_back({74.0f, e4, b, s.weapon("АК-74"), {BodyRegion::Torso, 0.95f, 1.0f}});
}

}  // namespace

void play_sample_battle(const std::filesystem::path& data_dir, std::unique_ptr<Journal> journal) {
    Stage stage(data_dir);
    write_story(stage);

    Parts parts = make_sample_parts(stage.setup.map, stage.catalog, std::make_shared<const Script>(std::move(stage.script)));
    parts.journal = std::move(journal);
    Battle battle(std::move(stage.setup), std::move(parts), stage.catalog, {});
    battle.run_seconds(battle_seconds);
    battle.finish();
}

}  // namespace callsign::sample
