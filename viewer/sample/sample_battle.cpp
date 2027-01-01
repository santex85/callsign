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
constexpr float north = 1.57f;

class Stage {
public:
    explicit Stage(const std::filesystem::path& data_dir) {
        const auto loader = make_data();
        catalog = loader->load_catalog(data_dir);
        setup.seed = 7;
        setup.map = loader->load_map(data_dir / "maps/prototype.toml");
        setup.environment.light = 0.3f;
        land_ = make_terrain(setup.map);
        setup.fighters = loader->load_fighters(data_dir / "common/fighters.toml", catalog);
        script.cues.resize(setup.fighters.size());
    }

    WeaponId weapon(const std::string& name) const {
        for (std::uint32_t i = 0; i < catalog.weapons.size(); ++i) {
            if (catalog.weapons[i].name == name) return {i};
        }
        throw std::runtime_error("в каталоге нет оружия " + name);
    }
    FighterId fighter(const std::string& name) const {
        for (std::uint32_t i = 0; i < setup.fighters.size(); ++i) {
            if (setup.fighters[i].name == name) return {i};
        }
        throw std::runtime_error("в файле нет бойца " + name);
    }
    Vec3 on_ground(Vec2 p) const { return {p.x, p.y, land_->height_at(p)}; }
    Vec3 chest(Vec2 p) const { return on_ground(p) + Vec3{0.0f, 0.0f, 1.0f}; }

    void place(FighterId id, Vec2 p, Stance stance, float facing, Order order) {
        FighterSpec& f = setup.fighters[id.value];
        f.pose = {on_ground(p), facing, stance, false};
        f.order = order;
    }
    FighterId add_enemy(Vec2 p, const std::string& gun, Order order) {
        FighterSpec f;
        f.name = "Противник " + std::to_string(++enemies_);
        f.side = Side::Theirs;
        f.loadout = {weapon(gun), gun == "ПКМ" ? 100 : 30, 90, weapon("РГД-5"), 1, 1};
        setup.fighters.push_back(f);
        script.cues.emplace_back();
        const FighterId id{static_cast<std::uint32_t>(setup.fighters.size() - 1)};
        place(id, p, Stance::Crouching, -north, order);
        return id;
    }

    Catalog catalog;
    BattleSetup setup;
    Script script;

private:
    std::unique_ptr<Terrain> land_;
    int enemies_ = 0;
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

void write_ours(Stage& s, FighterId gunner) {
    const Vec2 ravine{54.5f, 72.0f};
    const Order hold{OrderKind::Hold, s.on_ground({50, 33}), 35.0f, RiskLimit::SparePeople};
    const FighterId master = s.fighter("Мастер"), owl = s.fighter("Сыч"), flint = s.fighter("Кремень"), match = s.fighter("Спичка"),
                    fox = s.fighter("Лис"), doc = s.fighter("Док"), anchor = s.fighter("Якорь"), kid = s.fighter("Малёк");
    s.place(master, {69.5f, 32.7f}, Stance::Standing, north, hold);
    s.place(owl, {25, 45}, Stance::Crouching, north, {OrderKind::Scout, s.on_ground({25, 45}), 5.0f, RiskLimit::SparePeople});
    s.place(flint, {66, 34}, Stance::Standing, north, hold);
    s.place(match, {63, 33}, Stance::Standing, north, hold);
    s.place(fox, {39, 32.25f}, Stance::Standing, north, hold);
    s.place(doc, {81, 33.75f}, Stance::Standing, north, hold);
    s.place(anchor, {33, 34.1f}, Stance::Standing, north, hold);
    s.place(kid, {42, 31.5f}, Stance::Crouching, 0.0f, hold);

    const RejectedOption run_out = no(ActionKind::MoveTo, s.on_ground({50, 45}), 0.1f, "Наверху убьют сразу", {{A::Threat, -0.9f}});
    const RejectedOption look = no(ActionKind::Peek, s.chest(ravine), 0.3f, "Высунешься под мины", {{A::Threat, -0.7f}, {A::Order, 0.2f}});
    const RejectedOption sit = no(ActionKind::Wait, {}, 0.4f, "Если отсидеться, они дойдут до окопа", {{A::Order, -0.5f}, {A::Cover, 0.3f}});

    Lines(s, master)
        .wait(0, Stance::Standing, "Слушаю, что скажет пост", {{A::Order, 0.4f}, {A::Knowledge, 0.2f}}, sit)
        .wait(16, Stance::Prone, "Мины: лежу на дне, пока не стихнет", {{A::Threat, 0.9f}, {A::Cover, 0.6f}}, look)
        .aim(36, ActionKind::Peek, ravine, "Мины стихли, значит, пехота уже близко", {{A::Knowledge, 0.7f}, {A::Order, 0.4f}, {A::Threat, -0.3f}}, sit)
        .aim(58, ActionKind::Shoot, {54.5f, 68}, "Вижу их у выхода из лощины, стреляю", {{A::Order, 0.6f}, {A::Knowledge, 0.5f}, {A::Threat, -0.2f}}, sit)
        .aim(100, ActionKind::Peek, {58, 90}, "Уходят. Смотрю, не вернутся ли", {{A::Knowledge, 0.5f}, {A::RiskLimit, 0.3f}},
             no(ActionKind::MoveTo, s.on_ground(ravine), 0.1f, "Догонять нельзя: велено беречь людей", {{A::RiskLimit, -0.8f}}));
    Lines(s, owl)
        .wait(0, Stance::Crouching, "В посадке хруст, слушаю дальше", {{A::Knowledge, 0.5f}, {A::Order, 0.5f}},
              no(ActionKind::Shoot, s.chest({14, 60}), 0.2f, "Не вижу, в кого стрелять", {{A::Knowledge, -0.6f}}))
        .go(8, {{22.6f, 38}, {25, 32.5f}, {26.4f, 31}}, 2.2f, Stance::Crouching, "Там люди. Одному на посту не удержаться, ухожу в окоп",
            {{A::Threat, 0.6f}, {A::Cover, 0.5f}, {A::Order, -0.3f}}, no(ActionKind::Wait, {}, 0.4f, "На посту мелко и далеко от своих", {{A::Order, 0.3f}, {A::Cover, -0.6f}}))
        .wait(20, Stance::Prone, "Мины: лежу на дне", {{A::Threat, 0.8f}, {A::Cover, 0.6f}}, look)
        .aim(44, ActionKind::Shoot, {14, 88}, "Бью по вспышкам в посадке, чтобы пулемёт замолчал", {{A::Knowledge, 0.6f}, {A::Order, 0.4f}, {A::Threat, -0.3f}}, sit)
        .aim(90, ActionKind::Peek, {14, 88}, "Пулемёт молчит, проверяю", {{A::Knowledge, 0.5f}, {A::Threat, -0.2f}}, sit);
    Lines(s, flint)
        .wait(0, Stance::Standing, "Держу свой сектор", {{A::Order, 0.8f}, {A::Character, 0.3f}}, sit)
        .wait(16, Stance::Prone, "Мины: лежу на дне, пулемёт берегу", {{A::Threat, 0.9f}, {A::Cover, 0.6f}}, look)
        .wait(40, Stance::Crouching, "Пули бьют в бруствер, здесь не высунуться", {{A::Threat, 0.8f}, {A::Cover, 0.4f}, {A::Order, -0.3f}},
              no(ActionKind::Shoot, s.chest(ravine), 0.3f, "Пулемёт из посадки достанет меня первым", {{A::Threat, -0.8f}, {A::Order, 0.4f}}))
        .go(47, {{73.9f, 31.1f}, {77, 32.3f}}, 1.5f, Stance::Crouching, "Справа меня закроет куча, перехожу туда",
            {{A::Cover, 0.8f}, {A::Order, 0.4f}, {A::Threat, 0.3f}}, no(ActionKind::Wait, {}, 0.4f, "Отсюда я никого не остановлю", {{A::Order, -0.5f}}))
        .aim(58, ActionKind::Shoot, {54.5f, 66}, "Они на открытом месте, бью наискось", {{A::Order, 0.7f}, {A::Cover, 0.4f}, {A::Supplies, -0.1f}}, sit)
        .own(76, ActionKind::BandageSelf, "Задело руку, перевязываю", {{A::State, 0.7f}, {A::Threat, -0.2f}},
             no(ActionKind::Shoot, s.chest({54, 60}), 0.5f, "Рука не держит пулемёт", {{A::State, -0.6f}, {A::Order, 0.6f}}))
        .aim(94, ActionKind::Peek, ravine, "Рука перевязана, снова смотрю за сектором", {{A::Order, 0.7f}, {A::State, -0.3f}}, sit);
    Lines(s, match)
        .wait(0, Stance::Standing, "Жду ленту от Малька", {{A::Supplies, 0.6f}, {A::Order, 0.3f}}, sit)
        .wait(16, Stance::Prone, "Мины: вжимаюсь в дно", {{A::Threat, 0.9f}, {A::State, 0.3f}}, look)
        .aim(60, ActionKind::Shoot, {55, 66}, "Кремень стреляет, помогаю ему", {{A::Knowledge, 0.5f}, {A::Character, 0.4f}, {A::Threat, -0.4f}}, sit)
        .own(80, ActionKind::Reload, "В магазине почти пусто, меняю", {{A::Supplies, 0.8f}, {A::Threat, -0.1f}}, run_out)
        .aim(86, ActionKind::Shoot, {56, 78}, "Отходят, стреляю вслед", {{A::Character, 0.5f}, {A::Order, 0.2f}, {A::Supplies, -0.3f}}, sit)
        .aim(104, ActionKind::Peek, {58, 90}, "Никого не вижу, слежу", {{A::Knowledge, 0.4f}, {A::Order, 0.4f}}, sit);
    Lines(s, fox)
        .aim(0, ActionKind::Peek, {14, 60}, "Сыч насторожился, смотрю туда же", {{A::Character, 0.5f}, {A::Knowledge, 0.3f}},
             no(ActionKind::MoveTo, s.on_ground({20, 50}), 0.5f, "Сходил бы проверить, но велено держать окоп", {{A::Character, 0.6f}, {A::Order, -0.5f}}))
        .wait(16, Stance::Prone, "Мины: лежу на дне", {{A::Threat, 0.8f}, {A::Cover, 0.6f}}, look)
        .aim(50, ActionKind::Shoot, {54.5f, 70}, "Идут к Мальку, задерживаю", {{A::Knowledge, 0.6f}, {A::Order, 0.5f}, {A::Threat, -0.4f}}, sit)
        .aim(70, ActionKind::ThrowGrenade, {51, 57}, "Залегли близко, пулей не достать, бросаю гранату", {{A::Knowledge, 0.6f}, {A::Supplies, -0.2f}, {A::Threat, 0.3f}},
             no(ActionKind::Shoot, s.chest({51, 57}), 0.5f, "Лежат за складкой, не попаду", {{A::Knowledge, -0.4f}}))
        .wait(73, Stance::Prone, "Сейчас рванёт, прячусь", {{A::Threat, 0.7f}, {A::Cover, 0.6f}}, look)
        .aim(78, ActionKind::Shoot, {54, 66}, "Поднялись и уходят, стреляю", {{A::Order, 0.5f}, {A::Knowledge, 0.5f}}, sit)
        .aim(104, ActionKind::Peek, {14, 88}, "Слежу за посадкой", {{A::Order, 0.4f}, {A::Knowledge, 0.3f}}, sit);
    Lines(s, doc)
        .wait(0, Stance::Standing, "Держу правый край", {{A::Order, 0.7f}}, sit)
        .wait(16, Stance::Prone, "Мины: лежу на дне", {{A::Threat, 0.8f}, {A::Cover, 0.6f}}, look)
        .wait(36, Stance::Crouching, "Малёк ранен, но под огнём к нему не доползти. Жду перерыва", {{A::Threat, 0.6f}, {A::RiskLimit, 0.4f}, {A::Character, -0.5f}},
              no(ActionKind::MoveTo, s.on_ground({50, 33}), 0.5f, "Ползти сейчас значит получить второго раненого", {{A::Character, 0.6f}, {A::Threat, -0.7f}}))
        .go(90, {{74, 31.1f}, {66, 34}, {57.4f, 31.2f}, {51, 33.2f}}, 1.6f, Stance::Crouching, "Стрельба стихла, иду к Мальку",
            {{A::Character, 0.7f}, {A::Knowledge, 0.4f}, {A::Threat, -0.2f}}, no(ActionKind::Wait, {}, 0.3f, "Дольше ждать нельзя, он теряет кровь", {{A::Character, -0.6f}}));
    Lines(s, anchor)
        .wait(0, Stance::Standing, "Держу свой участок", {{A::Order, 0.6f}}, sit)
        .wait(16, Stance::Prone, "Мины: лежу на дне", {{A::Threat, 0.8f}, {A::Cover, 0.6f}}, look)
        .go(29, {{35.1f, 35}, {41, 31.5f}, {46, 33}}, 1.8f, Stance::Crouching, "Малёк ранен, бегу к нему",
            {{A::Character, 1.0f}, {A::Order, -0.5f}, {A::Threat, -0.4f}}, no(ActionKind::Wait, {}, 0.6f, "Приказ держать место, но там Малёк", {{A::Order, 0.7f}, {A::Character, -0.8f}}))
        .aim(52, ActionKind::Shoot, {54.5f, 70}, "Малёк рядом и перевязывается, прикрываю его", {{A::Character, 0.6f}, {A::Order, 0.3f}, {A::Threat, -0.4f}}, sit, Stance::Crouching)
        .wait(98, Stance::Crouching, "Остаюсь с Мальком", {{A::Character, 0.7f}},
              no(ActionKind::MoveTo, s.on_ground(ravine), 0.3f, "Хочется догнать, но Малька не брошу", {{A::Character, -0.7f}, {A::RiskLimit, -0.4f}}));
    Lines(s, kid)
        .go(0, {{49, 34.1f}, {57.4f, 31.2f}, {61, 32.4f}}, 0.35f, Stance::Crouching, "Несу ленту Кремню", {{A::Order, 0.7f}, {A::Supplies, 0.3f}}, sit)
        .wait(15, Stance::Crouching, "Замер: страшно, не знаю, куда деться", {{A::State, 0.9f}, {A::Threat, 0.5f}},
              no(ActionKind::MoveTo, s.on_ground({41, 31.5f}), 0.5f, "Ноги не слушаются", {{A::Cover, 0.7f}, {A::State, -0.9f}}))
        .wait(19, Stance::Prone, "Вжимаюсь в дно хода, он мелкий", {{A::Threat, 0.8f}, {A::Cover, 0.3f}}, run_out)
        .own(28, ActionKind::BandageSelf, "Нога в крови, перевязываю сам", {{A::State, 0.9f}, {A::Supplies, 0.2f}},
             no(ActionKind::MoveTo, s.on_ground({41, 31.5f}), 0.4f, "С такой ногой не доползу, сначала кровь", {{A::Cover, 0.6f}, {A::State, -0.7f}}))
        .wait(46, Stance::Prone, "Лежу и не высовываюсь, Якорь рядом", {{A::State, 0.6f}, {A::Cover, 0.3f}, {A::Trust, 0.2f}}, run_out);

    const WeaponId mortar = s.weapon("82-мм миномёт");
    for (const auto& [at, x, y] : {std::tuple{12.5f, 52.0f, 46.0f}, {15.5f, 38.0f, 39.5f}, {18.5f, 60.0f, 38.5f}, {22.0f, 72.0f, 39.0f},
                                   {24.5f, 47.5f, 37.5f}, {28.5f, 30.0f, 40.0f}, {31.5f, 63.0f, 28.0f}}) {
        const Vec3 place = s.on_ground({x, y});
        s.setup.scripted_launches.push_back({static_cast<Tick>(at * 20.0f), {{}, mortar, place + Vec3{0, 30, 100}, place, 0.0f}});
    }
    s.script.wounds.push_back({27.0f, kid, {}, mortar, {BodyRegion::Leg, 0.5f, 0.6f}});
    s.script.wounds.push_back({74.0f, flint, gunner, s.weapon("ПКМ"), {BodyRegion::Arm, 0.3f, 0.3f}});
}

FighterId write_enemies(Stage& s) {
    const Order cover{OrderKind::Cover, s.on_ground({50, 33}), 20.0f, RiskLimit::Normal};
    const Order take{OrderKind::Take, s.on_ground({50, 33}), 5.0f, RiskLimit::Normal};
    const RejectedOption advance = no(ActionKind::MoveTo, s.on_ground({40, 60}), 0.2f, "В поле нас перебьют", {{A::Threat, -0.8f}});
    const RejectedOption stay = no(ActionKind::Wait, {}, 0.3f, "В лощине накроют", {{A::Threat, -0.4f}, {A::Order, -0.3f}});

    const FighterId gunner = s.add_enemy({14, 88}, "ПКМ", cover);
    Lines(s, gunner)
        .wait(0, Stance::Prone, "Жду, пока отработает миномёт", {{A::Order, 0.7f}}, advance)
        .aim(37, ActionKind::Shoot, {66, 34}, "Прижимаю их пулемётную ячейку", {{A::Order, 0.8f}, {A::Cover, 0.3f}}, advance, Stance::Prone)
        .aim(64, ActionKind::Shoot, {77, 33}, "Их пулемёт перешёл правее, бью туда", {{A::Knowledge, 0.5f}, {A::Order, 0.6f}}, advance, Stance::Prone)
        .wait(88, Stance::Prone, "Наши отошли, больше не стреляю", {{A::Supplies, 0.4f}, {A::Order, 0.3f}}, advance);
    for (const Vec2 p : {Vec2{11, 90.5f}, Vec2{12, 86}, Vec2{9.5f, 88}}) {
        Lines(s, s.add_enemy(p, "АК-74", cover))
            .wait(0, Stance::Prone, "Жду, пока отработает миномёт", {{A::Order, 0.7f}}, advance)
            .aim(39, ActionKind::Peek, {30, 34}, "Смотрю, не обходят ли посадкой", {{A::Order, 0.5f}, {A::Knowledge, 0.3f}}, advance, Stance::Prone);
    }
    // Две тройки: вторая идёт на 4 секунды позже.
    for (int i = 0; i < 6; ++i) {
        const float late = i < 3 ? 0.0f : 4.0f;
        const float shift = 1.5f * static_cast<float>(i % 3 - 1);
        const FighterId id = s.add_enemy({62.5f + shift, i < 3 ? 97.0f : 99.0f}, "АК-74", take);
        Lines lines(s, id);
        lines.wait(0, Stance::Crouching, "Жду в лощине, пока падают мины", {{A::Threat, 0.6f}, {A::Order, 0.3f}}, advance)
            .go(33 + late, {{58 + shift, 90}, {60 + shift, 80}, {54.5f + shift, 73}}, 1.9f, Stance::Crouching, "Мины стихли, идём лощиной",
                {{A::Order, 0.8f}, {A::Cover, 0.5f}, {A::Threat, -0.3f}}, stay)
            .go(51 + late, {{52.0f + 2.0f * shift, i < 3 ? 57.0f : 64.0f}}, 2.5f, Stance::Standing, "До окопа близко, рывок",
                {{A::Order, 0.8f}, {A::Threat, -0.6f}}, stay)
            .aim(59 + late, ActionKind::Shoot, {49 + shift, 35}, "Залёг, стреляю по окопу", {{A::Threat, 0.7f}, {A::Order, 0.3f}}, stay, Stance::Prone)
            .go(76 + late, {{54.5f + shift, 73}, {60 + shift, 80}, {58 + shift, 90}, {62 + shift, 98}}, 2.2f, Stance::Crouching,
                "Двое выбиты, не пройдём. Отхожу", {{A::State, 0.6f}, {A::Threat, 0.7f}, {A::Order, -0.5f}},
                no(ActionKind::Shoot, s.chest({49, 35}), 0.3f, "Останемся, лягут все", {{A::Order, 0.3f}, {A::Threat, -0.8f}}));
        const FighterId flint = s.fighter("Кремень");
        if (i == 1) s.script.wounds.push_back({62.0f, id, flint, s.weapon("ПКМ"), {BodyRegion::Torso, 0.95f, 1.0f}});
        if (i == 3) s.script.wounds.push_back({66.0f, id, flint, s.weapon("ПКМ"), {BodyRegion::Leg, 0.75f, 0.5f}});
    }
    return gunner;
}

}  // namespace

void play_sample_battle(const std::filesystem::path& data_dir, std::unique_ptr<Journal> journal) {
    Stage stage(data_dir);
    const FighterId gunner = write_enemies(stage);
    write_ours(stage, gunner);
    stage.setup.scripted_flares.push_back({static_cast<Tick>(70 * 20), {0}, {58, 78, 300}});

    Parts parts = make_sample_parts(stage.setup.map, stage.catalog, std::make_shared<const Script>(std::move(stage.script)));
    parts.journal = std::move(journal);
    Battle battle(std::move(stage.setup), std::move(parts), stage.catalog, {});
    battle.run_seconds(battle_seconds);
    battle.finish();
}

}  // namespace callsign::sample
