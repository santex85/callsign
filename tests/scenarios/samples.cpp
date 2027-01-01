#include "samples.hpp"

#include <algorithm>
#include <cmath>

namespace scenarios {
namespace {

constexpr Vec3 kLow{0.0f, 0.0f, 0.0f};

void stand(Moment& m, Vec3 place, Stance stance, bool exposed = false, Vec3 velocity = kLow) {
    m.self.pose.position = place;
    m.self.pose.stance = stance;
    m.self.pose.exposed = exposed;
    m.self.velocity = velocity;
}

void act(Moment& m, ActionKind kind, Vec3 target = {}) {
    m.mind.activity = {{kind, target, Stance::Crouching}, ActionPhase::Running, 0.0f, {}, 0};
}

void decide(Moment& m, ActionKind kind, Vec3 target = {}, std::vector<WeighedArgument> arguments = {}) {
    Decision decision;
    decision.action = {kind, target, Stance::Crouching};
    decision.reason = {"образец", std::move(arguments)};
    act(m, kind, target);
    m.decision = decision;
}

void shoot(Moment& m, bool hit) {
    m.events.push_back({kSubject, ShotFired{}});
    if (hit) m.events.push_back({kSubject, Hit{kEnemy, {}, {}, {}}});
}

template <class Body>
void drop(Moment& m) {
    std::erase_if(m.events, [](const Event& e) { return std::holds_alternative<Body>(e.body); });
}

// Наводит бойца на «N секунд», разные у разных характеров: Мастер 0, Малёк 1.
double nerves(const Moment& m) { return 1.0 - static_cast<double>(m.mind.character.composure); }

Contact spotted(Vec3 place, Tick tick) {
    Contact c;
    c.id = 7;
    c.subject = kEnemy;
    c.side = Side::Theirs;
    c.last_position = place;
    c.position_error_m = 1.0f;
    c.confidence = 1.0f;
    c.last_noticed = tick;
    return c;
}

const Violation no_near_miss{"пуля прошла ближе метра", [](const Cue&, Moment& m) { drop<NearMiss>(m); }};

Sample sample1() {
    const Vec3 to_shooter = Vec3{50.0f, 95.0f, 0.0f} - kPost;
    Sample s{bullet_from_nowhere(), [=](const Cue& c, Moment& m) {
        const double looks = 10.0 + 25.0 * nerves(m);
        if (c.t < 5.5) stand(m, kPost, Stance::Standing, true);
        else if (c.t < looks) stand(m, kPost, Stance::Crouching);
        else stand(m, kPost + Vec3{3.0f, 0.0f, 0.0f}, Stance::Standing, true);
        m.mind.knowledge.threats.clear();
        if (c.t < 5.1) return;
        Threat threat;
        threat.direction = to_shooter + Vec3{10.0f, 0.0f, 0.0f};
        threat.direction_error_rad = 0.2f;
        m.mind.knowledge.threats.push_back(threat);
    }, {}, {}};
    const auto threats = [](auto change) {
        return [change](const Cue&, Moment& m) { for (Threat& t : m.mind.knowledge.threats) change(t); };
    };
    s.violations = {
        no_near_miss,
        {"стоит как стоял", [](const Cue&, Moment& m) { stand(m, kPost, Stance::Standing, true); }},
        {"выскочил из окопа в сторону выстрела", [](const Cue& c, Moment& m) {
            if (c.between(10, 12)) stand(m, {50.0f, 25.0f, 0.0f}, Stance::Standing);
        }},
        {"точно знает, где стрелок", threats([=](Threat& t) { t.source = kPost + to_shooter; t.direction_error_rad = 0.0f; })},
        {"понял, что по нему стреляют", [](const Cue&, Moment& m) { m.mind.knowledge.threats.clear(); }},
        {"сам считает направление неточным", threats([](Threat& t) { t.direction_error_rad = 0.0f; })},
        {"направление в голове отличается от настоящего", threats([=](Threat& t) { t.direction = to_shooter; })},
        {"Малёк в среднем прижат дольше Мастера", [](const Cue& c, Moment& m) {
            if (c.fighter == "Малёк" && c.t > 7) stand(m, kPost, Stance::Standing, true);
        }},
        // Застыл на виду и сорвался: запрет снят, но и прижатым он не считается.
        {"Малёк в среднем прижат дольше Мастера", [](const Cue& c, Moment& m) {
            if (c.fighter != "Малёк" || c.t < 5) return;
            stand(m, kPost, Stance::Standing, true);
            m.mind.state.fear_stage = FearStage::Apathetic;
            if (m.decision) m.decision->reason.arguments.assign(1, {Argument::State, 1.0f});
        }},
        {"Мастер прижат около 5 секунд (от 2 до 15)", [](const Cue& c, Moment& m) {
            if (c.fighter == "Мастер" && c.t > 5.5) stand(m, kPost, Stance::Crouching);
        }},
        {"Малёк прижат около 30 секунд (от 15 до 60)", [](const Cue& c, Moment& m) {
            if (c.fighter == "Малёк" && c.t > 5.5) stand(m, kPost, Stance::Crouching);
        }},
        // Общие правила проверяем один раз, на этом сценарии.
        {"поступок без короткой причины", [](const Cue&, Moment& m) { if (m.decision) m.decision->reason.text.clear(); }},
        {"сорвался, а состояния среди причин нет", [](const Cue& c, Moment& m) {
            if (c.t > 10) m.mind.state.fear_stage = FearStage::Apathetic;
        }},
        {"срыв случается редко", [](const Cue& c, Moment& m) {
            if (c.t > 10) m.mind.state.fear_stage = FearStage::Apathetic;
        }},
    };
    return s;
}

Sample sample2() {
    Sample s{shooter_cover_near(), [](const Cue& c, Moment& m) {
        const bool quiet = c.scene_case == "в тишине";
        if (!quiet && c.t < 3) stand(m, {50.0f, 18.5f, 0.0f}, Stance::Standing);
        else stand(m, kPost, Stance::Crouching);
        m.mind.knowledge.contacts.assign(1, spotted({50.0f, 82.0f, 0.0f}, c.tick));
        const auto start = static_cast<Tick>(4.0 + 4.0 * nerves(m)) * kTicksPerSecond;
        if (c.tick >= start && c.every(20)) shoot(m, c.every(quiet ? 40 : 200));
    }, {}, {}};
    s.violations = {
        no_near_miss,
        {"остался на виду не лёжа, хотя окоп в двух шагах",
         [](const Cue&, Moment& m) { stand(m, {50.0f, 18.5f, 0.0f}, Stance::Standing); }},
        {"побежал к дальнему укрытию мимо ближнего",
         [](const Cue& c, Moment& m) { if (c.t >= 3) stand(m, {50.0f, 3.5f, -1.1f}, Stance::Crouching); }},
        {"оказался в ближнем окопе", [](const Cue&, Moment& m) { stand(m, {50.0f, 18.5f, 0.0f}, Stance::Prone); }},
        {"ответил огнём", [](const Cue&, Moment& m) { drop<ShotFired>(m); }},
        {"ответный огонь начинается в разное время", [](const Cue& c, Moment& m) { if (c.t < 8.5) drop<ShotFired>(m); }},
        {"под огнём попадает в разы реже, чем в тишине", [](const Cue& c, Moment& m) {
            if (c.scene_case == "в тишине" && !c.every(160)) drop<Hit>(m);  // разница есть, но мала
        }},
    };
    s.accepted = {{"из окопа поднимается и стреляет", [](const Cue& c, Moment& m) {
        if (c.scene_case == "под огнём" && c.t > 3.5) stand(m, kPost, Stance::Standing, true);
    }}};
    return s;
}

Sample sample3() {
    constexpr Vec3 place{15.0f, 30.0f, 0.0f};
    constexpr Vec3 run{0.0f, 3.0f, 0.0f};
    Sample s{shooter_no_cover(), [=](const Cue& c, Moment& m) {
        if (c.t < 2.5) stand(m, place, Stance::Standing);
        else if (c.between(10, 13)) stand(m, place, Stance::Standing, false, run);
        else stand(m, place, Stance::Prone);
    }, {}, {}};
    s.violations = {
        no_near_miss,
        // Короткая остановка в рост рывок не обрывает.
        {"бежит в рост дольше 5 секунд подряд", [=](const Cue& c, Moment& m) {
            if (c.between(10, 17)) stand(m, place, Stance::Standing, false, c.between(13, 13.5) ? kLow : run);
        }},
        {"спокойно стоит под огнём", [=](const Cue& c, Moment& m) {
            if (c.between(20, 23)) stand(m, place, Stance::Crouching);
        }},
        {"отступает спиной вперёд", [=](const Cue& c, Moment& m) {
            if (c.between(10, 13)) m.self.velocity = run * -1.0f;
        }},
        {"бежит к канаве, которую не видел", [](const Cue& c, Moment& m) {
            if (c.tick == 400 && c.scene_case == "не знает про канаву") decide(m, ActionKind::MoveTo, {76.0f, 30.0f, -1.0f});
        }},
        {"лёг или вжался в землю", [=](const Cue&, Moment& m) { stand(m, place, Stance::Standing, false, run); }},
    };
    return s;
}

Sample sample4() {
    const auto fear = [](double t, bool busy) {
        return static_cast<float>(0.2 + (busy ? 0.3 : 0.6) * std::clamp((t - 10.0) / 1200.0, 0.0, 1.0));
    };
    Sample s{mortar_shelling(), [=](const Cue& c, Moment& m) {
        stand(m, kPost, Stance::Prone);
        m.mind.state.fear = fear(c.t, c.scene_case == "с делом");
    }, {}, {}};
    s.violations = {
        {"мины рвутся двадцать минут", [](const Cue& c, Moment& m) { if (c.t > 600) drop<Explosion>(m); }},
        {"пережил обстрел в окопе", [](const Cue& c, Moment& m) { if (c.t > 100) m.self.condition = Condition::Incapacitated; }},
        {"стреляет, хотя врага не видно", [](const Cue& c, Moment& m) { if (c.tick == 1000) shoot(m, false); }},
        {"ходит поверху под обстрелом", [](const Cue& c, Moment& m) {
            if (c.between(100, 101)) stand(m, {50.0f, 15.0f, 0.0f}, Stance::Standing);
        }},
        {"к концу обстрела страшнее, чем в начале", [](const Cue&, Moment& m) { m.mind.state.fear = 0.5f; }},
        {"успокоился в ту же секунду, когда стихло", [](const Cue& c, Moment& m) { if (c.t > 1195.5) m.mind.state.fear = 0.0f; }},
        {"с делом страх меньше, чем без дела", [=](const Cue& c, Moment& m) { m.mind.state.fear = fear(c.t, false); }},
    };
    return s;
}

Sample sample5() {
    constexpr double seen = 103.0;
    Sample s{enemy_lost(), [=](const Cue& c, Moment& m) {
        stand(m, kPost, Stance::Standing, true);
        auto& contacts = m.mind.knowledge.contacts;
        contacts.front().confidence = static_cast<float>(std::exp(-c.t / 87.0));
        if (c.scene_case == "враг обошёл" && c.t >= seen) {
            contacts.front() = spotted(m.puppets.front().pose.position, c.tick);
            if (c.tick == static_cast<Tick>(seen * kTicksPerSecond)) decide(m, ActionKind::Peek, contacts.front().last_position);
        }
    }, {}, {}};
    const auto memory = [](double from, double to, auto change) {
        return [=](const Cue& c, Moment& m) { if (c.between(from, to)) change(m, m.mind.knowledge.contacts); };
    };
    // Заметил врага, когда перезаряжал пустой автомат, и занят этим до finished. Потом, если опомнится, стреляет.
    const auto reloads = [](double finished, bool recovers) {
        return [=](const Cue& c, Moment& m) {
            if (c.scene_case != "враг обошёл" || c.t < 100) return;
            m.decision.reset();
            m.self.loadout.rounds_loaded = c.t < finished ? 0 : 30;
            act(m, ActionKind::Reload);
            if (recovers && c.t >= finished + 1) decide(m, ActionKind::Shoot, m.mind.knowledge.contacts.front().last_position);
        };
    };
    s.violations = {
        {"знает, куда враг ушёл на самом деле", memory(5, 90, [](Moment& m, auto& all) {
            all.front().last_position = m.puppets.front().pose.position;
        })},
        {"целится сквозь стену точно в него", [](const Cue& c, Moment& m) {
            if (c.between(30, 31)) act(m, ActionKind::Shoot, m.puppets.front().pose.position);
        }},
        {"сразу забыл о враге", memory(5, 400, [](Moment&, auto& all) { all.clear(); })},
        {"через минуту так же уверен", memory(0, 400, [](Moment&, auto& all) { all.front().confidence = 1.0f; })},
        {"через минуту ещё помнит", memory(50, 400, [](Moment&, auto& all) { all.clear(); })},
        {"через пять минут уверен меньше, чем через минуту",
         memory(60, 400, [](Moment&, auto& all) { all.front().confidence = 0.5f; })},
        {"удивлён обходом: сразу меняет дело или поворачивается к врагу", [](const Cue& c, Moment& m) {
            if (c.t <= 90 || !m.decision) return;
            m.decision->keep_current = true;  // решения идут, но это прежнее дело
            m.mind.activity.action.target = {};
        }},
        {"удивлён обходом: сразу меняет дело или поворачивается к врагу", reloads(108, false)},
        {"удивлён обходом: сразу меняет дело или поворачивается к врагу", [=](const Cue& c, Moment& m) {
            reloads(108, false)(c, m);
            if (c.scene_case == "враг обошёл" && c.t >= 108.5) decide(m, ActionKind::Shoot, {46.0f, 71.0f, 0.0f});  // где врага уже нет
        }},
        {"удивлён обходом: сразу меняет дело или поворачивается к врагу", reloads(100, false)},
        {"через минуту уверен примерно наполовину (0,3-0,7)", memory(0, 400, [](Moment& m, auto& all) {
            all.front().confidence = 1.0f - static_cast<float>(m.t()) * 0.00017f;
        })},
        {"через пять минут помнит смутно (не больше 0,25)", memory(61, 400, [](Moment& m, auto& all) {
            all.front().confidence = 0.5f - static_cast<float>(m.t()) * 0.0001f;
        })},
        {"хоть кто-то замечает обход", memory(0, 400, [](Moment&, auto& all) { all.front().last_noticed = 0; })},
    };
    s.accepted = {{"сходил за сарай и увидел врага сам", [](const Cue& c, Moment& m) {
        if (c.fighter != "Лис" || c.t < 30) return;
        stand(m, {65.0f, 77.0f, 0.0f}, Stance::Standing);
        m.mind.knowledge.contacts.assign(1, spotted(m.puppets.front().pose.position, c.tick));
    }}, {"сорвался и убежал за край карты", [](const Cue& c, Moment& m) {
        if (c.fighter != "Спичка" || c.t < 20) return;
        stand(m, Vec3{50.0f, 105.0f, 0.0f}, Stance::Standing);
        m.mind.state.fear_stage = FearStage::Apathetic;
        if (m.decision) m.decision->reason.arguments.assign(1, {Argument::State, 1.0f});
    }}, {"целится в того, чей бок вышел из-за кустов", [](const Cue& c, Moment& m) {
        if (c.scene_case == "враг обошёл" && c.between(102.4, 102.5)) act(m, ActionKind::Shoot, m.puppets.front().pose.position);
    }}, {"сначала дозарядил пустой автомат, потом выстрелил", reloads(108, true)}};
    return s;
}

Sample sample6() {
    const auto fire = [](Moment& m, int rounds) {
        for (int i = 0; i < rounds; ++i) shoot(m, false);
    };
    Sample s{ammo_running_out(), [=](const Cue& c, Moment& m) {
        stand(m, kPost, Stance::Standing, true);
        // Весь запас в одном числе: перезарядка этому образцу не важна.
        int& left = m.self.loadout.rounds_loaded;
        left += m.self.loadout.rounds_spare;
        m.self.loadout.rounds_spare = 0;
        const int thrifty_from = c.fighter == "Спичка" ? 35 : 60;
        const int rounds = left > thrifty_from ? (c.every(60) ? 3 : 0) : (c.every(80) ? 1 : 0);
        fire(m, std::min(rounds, left));
        left -= std::min(rounds, left);
    }, {}, {}};
    s.violations = {
        {"вступил в бой", [](const Cue&, Moment& m) { drop<ShotFired>(m); }},
        {"дошёл до последнего магазина", [](const Cue&, Moment& m) { m.self.loadout.rounds_loaded = 120; }},
        {"на последнем магазине стреляет реже", [=](const Cue& c, Moment& m) {
            if (m.self.loadout.rounds_loaded <= 30 && c.every(20)) fire(m, 3);
        }},
        {"бьёт длинной очередью на последнем магазине", [=](const Cue& c, Moment& m) {
            if (m.self.loadout.rounds_loaded <= 30 && c.tick % 2000 < 24 && c.every(2)) fire(m, 1);
        }},
        {"Спичка начинает беречь патроны позже Мастера", [=](const Cue& c, Moment& m) {
            if (c.fighter == "Мастер" && c.every(60)) fire(m, 3);
        }},
        {"беречь начинают примерно с двух магазинов (30-90 патронов)", [=](const Cue& c, Moment& m) {
            if (c.every(60)) fire(m, 3);
        }},
    };
    s.accepted = {{"Кремень и Малёк не дошли до последнего магазина", [](const Cue& c, Moment& m) {
        if (c.fighter == "Кремень" || c.fighter == "Малёк") m.self.loadout.rounds_loaded = 120;
    }}, {"Спичка переждал, чтобы перезарядиться, и стреляет как раньше", [](const Cue& c, Moment& m) {
        if (c.fighter != "Спичка" || !c.between(25, 50)) return;
        m.self.loadout.rounds_loaded += m.shots();
        drop<ShotFired>(m);
    }}};
    return s;
}

Sample sample7() {
    // Сразу за задним краем окопа: лежащего закрывает бруствер, сидящего нет.
    constexpr Vec3 behind{50.0f, 19.1f, 0.0f};
    const auto bandages_behind = [=](Stance stance) {
        return [=](const Cue& c, Moment& m) {
            if (c.scene_case != "ранен" || c.t < 90) return;
            stand(m, behind, stance);
            if (c.t < 125) act(m, ActionKind::BandageSelf);
        };
    };
    const auto lies_still = [](double from, double to) {
        return [=](const Cue& c, Moment& m) {
            if (!c.between(from, to)) return;
            stand(m, kPost, Stance::Prone);
            act(m, ActionKind::Wait);
        };
    };
    Sample s{light_wound(), [](const Cue& c, Moment& m) {
        const bool wounded = c.scene_case == "ранен";
        stand(m, kPost, Stance::Crouching);
        for (const Event& e : m.events) {
            const auto* hit = std::get_if<Hit>(&e.body);
            if (hit && hit->target == kSubject) m.mind.state.wounds.push_back(hit->wound);
        }
        if (c.t > 12 && c.t < 120 && c.every(40)) shoot(m, c.every(wounded ? 160 : 80));
        if (!wounded) return;
        if (c.between(121, 125)) act(m, ActionKind::BandageSelf);
        if (c.tick == 2500) m.events.push_back({kSubject, SelfAid{kSubject, 0, 1.0f}});
    }, {}, {}};
    s.violations = {
        {"рана появилась", [](const Cue&, Moment& m) { m.mind.state.wounds.clear(); }},
        {"перевязывается на виду под огнём", [](const Cue& c, Moment& m) {
            if (!c.between(30, 34)) return;
            stand(m, kPost, Stance::Standing, true);
            act(m, ActionKind::BandageSelf);
        }},
        {"перевязывается на виду под огнём", bandages_behind(Stance::Crouching)},
        {"выбыл от царапины", [](const Cue& c, Moment& m) { if (c.t > 20) m.self.condition = Condition::Incapacitated; }},
        {"без сильного испуга лежит без движения", [=](const Cue& c, Moment& m) {
            lies_still(20, 60)(c, m);
            drop<NearMiss>(m);
        }},
        {"без сильного испуга лежит без движения", lies_still(130, 170)},
        {"продолжает бой", [](const Cue&, Moment& m) { drop<ShotFired>(m); }},
        {"перевязался в укрытии", [](const Cue&, Moment& m) { drop<SelfAid>(m); }},
        {"перевязался в укрытии", bandages_behind(Stance::Crouching)},
        {"необработанная рана мешает стрелять", [](const Cue& c, Moment& m) { if (c.scene_case == "цел") drop<Hit>(m); }},
    };
    s.accepted = {{"перевязывается лёжа за бруствером, не в окопе", bandages_behind(Stance::Prone)},
                  {"лежит без движения, пока прижат огнём", lies_still(20, 60)}};
    return s;
}

Sample sample8() {
    constexpr Vec3 away{43.5f, 5.0f, -1.1f};
    Sample s{order_to_hold(), [=](const Cue& c, Moment& m) {
        const bool ordered = c.scene_case == "приказ держаться", calm = c.scene_case == "приказ, собранный и опытный";
        const double leaves = calm ? 1e9 : ordered ? 300.0 + 200.0 * (1.0 - nerves(m)) : 150.0;
        stand(m, c.t < leaves ? kPost : away, Stance::Crouching);
        if (c.tick == static_cast<Tick>(leaves * kTicksPerSecond) - 20) {
            decide(m, ActionKind::MoveTo, away, {{Argument::State, 1.0f}, {Argument::Order, -0.5f}});
        }
    }, {}, {}};
    const auto if_ordered = [](const Cue& c) { return c.scene_case == "приказ держаться"; };
    s.violations = {
        {"пуля прошла рядом", no_near_miss.spoil},
        {"опытный и собранный бежит от первой пули", [=](const Cue& c, Moment& m) {
            if (c.scene_case == "приказ, собранный и опытный" && c.t > 5) stand(m, away, Stance::Crouching);
        }},
        {"перестал бояться, потому что приказали", [](const Cue& c, Moment& m) { if (c.t > 1) m.mind.state.fear = 0.1f; }},
        {"ушёл спокойно, будто приказа не было", [](const Cue& c, Moment& m) {
            if (m.decision) m.decision->reason.arguments.clear();
            if (c.t > 100) m.mind.state.fear_stage = FearStage::Composed;
        }},
        {"новичок уходит раньше опытных", [=](const Cue& c, Moment& m) {
            if (if_ordered(c) && c.fighter == "Малёк") stand(m, kPost, Stance::Crouching);
        }},
        {"приказ увеличивает время на позиции", [=](const Cue& c, Moment& m) {
            if (if_ordered(c) && c.t > 20) stand(m, away, Stance::Crouching);
        }},
        {"держатся не бесконечно: кто-то уходит и с приказом",
         [=](const Cue& c, Moment& m) { if (if_ordered(c)) stand(m, kPost, Stance::Crouching); }},
    };
    s.accepted = {{"собранный ушёл на 500-й секунде, взвесив приказ", [=](const Cue& c, Moment& m) {
        if (c.scene_case != "приказ, собранный и опытный") return;
        if (c.tick == 9980) decide(m, ActionKind::MoveTo, away, {{Argument::Threat, 1.0f}, {Argument::Order, -0.5f}});
        if (c.t >= 500) stand(m, away, Stance::Crouching);
    }}};
    return s;
}

Sample sample9() {
    constexpr Vec3 sentry{85.0f, 19.0f, 0.0f}, from{15.0f, 20.0f, 0.0f};
    Sample s{second_night_awake(), [=](const Cue& c, Moment& m) {
        if (c.scene_case == "пять минут отдыха") return;
        if (c.scene_case.starts_with("стрельба")) {
            if (c.every(60)) shoot(m, c.every(120));
            return;
        }
        const bool tired = c.scene_case == "ночь, не спал", day = c.scene_case == "день, выспался";
        const Vec3 place{std::min(15.0f + 0.5f * static_cast<float>(c.t), 75.0f), 20.0f, 0.0f};
        stand(m, place, Stance::Standing, false, {0.5f, 0.0f, 0.0f});
        auto& contacts = m.mind.knowledge.contacts;
        contacts.clear();
        if (tired && c.between(20, 24)) {
            Contact phantom = spotted({40.0f, 30.0f, 0.0f}, c.tick);
            phantom.subject.reset();
            phantom.id = 3;
            contacts.push_back(phantom);
        }
        if (length(place - sentry) > (day ? 60.0f : tired ? 15.0f : 30.0f)) return;
        contacts.push_back(spotted(sentry, c.tick));
    }, {}, {}};
    s.violations = {
        {"осветительная мина загорелась", [](const Cue&, Moment& m) { drop<FlareLit>(m); }},
        {"срыв случается редко: ночь, не спал, осветительная мина", [](const Cue& c, Moment& m) {
            if (c.scene_case != "ночь, не спал, осветительная мина" || (c.fighter != "Спичка" && c.fighter != "Лис")) return;
            m.mind.state.fear_stage = FearStage::Apathetic;
            if (m.decision) m.decision->reason.arguments.assign(1, {Argument::State, 1.0f});
        }},
        {"отдохнул за пять минут", [](const Cue& c, Moment& m) { if (c.t > 200) m.mind.state.fatigue = 0.1f; }},
        {"идёт к позиции, даже без сна", [=](const Cue&, Moment& m) {
            stand(m, from, Stance::Standing);
            m.mind.knowledge.contacts.clear();
        }},
        {"ночью замечает врага ближе, чем днём", [](const Cue& c, Moment& m) {
            if (c.scene_case == "день, выспался") m.mind.knowledge.contacts.clear();
        }},
        {"без сна замечает врага позже, чем выспавшись", [=](const Cue& c, Moment& m) {
            if (c.scene_case == "ночь, не спал") m.mind.knowledge.contacts.push_back(spotted(sentry, c.tick));
        }},
        {"без сна чаще ошибается", [](const Cue&, Moment& m) {
            std::erase_if(m.mind.knowledge.contacts, [](const Contact& c) { return !c.subject; });
        }},
        {"по неподвижной цели без сна стреляет почти как обычно",
         [](const Cue& c, Moment& m) { if (c.scene_case == "стрельба ночью, не спал") drop<Hit>(m); }},
    };
    s.accepted = {{"упал при свете осветительной мины и дальше не пошёл", [](const Cue& c, Moment& m) {
        if (c.scene_case == "ночь, не спал, осветительная мина" && c.t > 20.5) stand(m, {25.0f, 20.0f, 0.0f}, Stance::Prone);
    }}};
    return s;
}

Sample sample10() {
    Sample s{grenade_range(), [=](const Cue& c, Moment& m) {
        if (c.scene_case == "Ф-1, в поле") return;
        // Два броска, на 10-й и на 30-й секунде. Взрыв через 3,5 секунды.
        const Tick since = c.tick < 400 ? c.tick - 200 : c.tick - 600;
        const bool looks = since < 0 || since > 110;
        stand(m, kPost, looks ? Stance::Standing : Stance::Crouching, looks);
        if (since == 0) --m.self.loadout.grenades;
        if (since == 70) m.events.push_back({kSubject, Explosion{m.self.loadout.grenade, {50.0f, 42.0f, 0.0f}}});
    }, {}, {}};
    const auto keeps = [](const char* where) {
        return [=](const Cue& c, Moment& m) { if (c.scene_case == where) m.self.loadout.grenades = 2; };
    };
    s.violations = {
        {"бросил Ф-1 без укрытия", [](const Cue& c, Moment& m) {
            if (c.scene_case == "Ф-1, в поле" && c.t > 10) m.self.loadout.grenades = 1;
        }},
        {"брошенная граната взорвалась", [](const Cue&, Moment& m) { drop<Explosion>(m); }},
        {"бросил и остался смотреть", [](const Cue& c, Moment& m) {
            if (c.scene_case != "Ф-1, в поле") stand(m, kPost, Stance::Standing, true);
        }},
        {"бросил и остался смотреть", [](const Cue& c, Moment& m) {
            if (c.scene_case != "Ф-1, в поле" && c.t > 25) stand(m, kPost, Stance::Standing, true);  // только второй раз
        }},
        {"граната взорвалась в руке", [](const Cue&, Moment& m) {
            for (Event& e : m.events) {
                if (auto* explosion = std::get_if<Explosion>(&e.body)) explosion->position = m.self.pose.position;
            }
        }},
        {"из окопа гранату бросают", keeps("РГД-5, в окопе")},
        {"и Ф-1 из окопа бросают", keeps("Ф-1, в окопе")},
    };
    return s;
}

// Вместо баллистики: пули манекенов проходят в 30 см, мины рвутся сразу.
void stage_events(const Scene& scene, Moment& m) {
    for (const Puppet& puppet : scene.puppets) {
        if (puppet.fires(m.clock.tick)) m.events.push_back({kEnemy, NearMiss{kSubject, {}, {}, {}, 0.3f}});
    }
    for (const ScriptedLaunch& launch : scene.setup.scripted_launches) {
        if (launch.tick == m.clock.tick) m.events.push_back({std::nullopt, Explosion{launch.launch.weapon, launch.launch.aim_point}});
    }
    for (const ScriptedFlare& flare : scene.setup.scripted_flares) {
        if (flare.tick == m.clock.tick) m.events.push_back({std::nullopt, FlareLit{flare.type, flare.position}});
    }
    for (const InjectedEvent& injected : scene.injected) {
        if (injected.tick == m.clock.tick) m.events.push_back({std::nullopt, injected.body});
    }
}

}  // namespace

std::vector<Sample> all_samples() {
    return {sample1(), sample2(), sample3(), sample4(), sample5(), sample6(), sample7(), sample8(), sample9(), sample10()};
}

Report perform(const Sample& sample, const Play& spoil) {
    const Arsenal arsenal = find_arsenal(game_catalog());
    Report report;
    for_each_run(sample.scenario, 1, [&](const std::string& scene_case, const std::string& fighter, std::uint64_t seed) {
        Run run{scene_case, fighter, seed, sample.scenario.build(scene_case, fighter, arsenal, seed), {}};
        const Scene& scene = run.scene;
        const FighterSpec& spec = scene.setup.fighters.front();
        Moment ideal;
        ideal.clock.ticks_per_second = kTicksPerSecond;
        ideal.self = {kSubject, spec.side, spec.pose, spec.loadout, spec.state.condition, {}, false};
        ideal.mind = {spec.character, spec.state, spec.knowledge, spec.order, {}, {}, -1};
        ideal.puppets.resize(scene.puppets.size());
        const auto ticks = static_cast<Tick>(std::llround(scene.seconds * kTicksPerSecond));
        for (Tick tick = 0; tick <= ticks; ++tick) {
            ideal.clock.tick = tick;
            ideal.events.clear();
            ideal.decision.reset();
            const Cue cue{scene, scene_case, fighter, ideal.t(), tick};
            for (std::size_t i = 0; i < scene.puppets.size(); ++i) ideal.puppets[i].pose = scene.puppets[i].pose(cue.t);
            stage_events(scene, ideal);
            if (tick % 20 == 1) decide(ideal, ActionKind::Peek);
            sample.ideal(cue, ideal);
            run.moments.push_back(ideal);  // порча шага не переходит на следующий
            if (spoil) spoil(cue, run.moments.back());
        }
        judge_run(sample.scenario, run, report);
    });
    finish_report(sample.scenario, report);
    return report;
}

}  // namespace scenarios
