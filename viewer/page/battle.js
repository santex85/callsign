// Бой из записи или тот, что ещё идёт: что было в любой миг. Здесь только счёт, без рисования.
'use strict';

const MARK = {shot: 0, nearMiss: 1, hit: 2, explosion: 3, incoming: 4, voice: 5, reload: 6, selfAid: 7, flare: 8, unheard: 9};
const OUT = {active: 0, down: 1, dead: 2};
const ORDER = {none: 0, take: 1, hold: 2, cover: 3, rescue: 5, withdraw: 6};
const REASON = {none: 0, enemyQuiet: 3, seal: 24, throwOut: 26, player: 27};
const OBEYING = -2;  // вместо причины отказа: исполняет
const WORD = {notSaid: 0, heard: 1, tooFar: 2, out: 3, taken: 4};  // что стало со словами игрока
const MOVE = 1;  // ActionKind::MoveTo
const RUSH = 'рывок';
const ACTS = ['ждёт', 'идёт', null, 'выглядывает', 'стреляет', 'перезаряжает', 'бросает гранату', 'перевязывает себя', 'перевязывает раненого'];  // по ActionKind, null: по позе
const BUSY = [5, 7, 8];  // доведёт до конца и вернётся к приказу: перезарядка и перевязка
const ACTION_WITH_TARGET = [1, 3, 4, 6];  // перейти, выглянуть, стрелять, бросить гранату

// Номер последней строки не позже tick, или -1.
function lastAt(count, tickOf, tick) {
  let low = 0, high = count;
  while (low < high) {
    const middle = (low + high) >> 1;
    if (tickOf(middle) <= tick) low = middle + 1;
    else high = middle;
  }
  return low - 1;
}

// «Не число» и бесконечность это ошибка ядра. Они приходят особыми числами (src/numbers.hpp) и остаются видны.
const MISSING = 4e15;  // боец этого не знает
const real = v => (v === 2e15 ? NaN : v === 3e15 ? Infinity : v === -3e15 ? -Infinity : v);
// Слово вместо такого числа, для обычного числа null.
const oddWord = v => (Number.isNaN(v) ? 'не число' : v === Infinity ? '+бесконечность' : v === -Infinity ? '−бесконечность' : null);
const percentText = v => oddWord(v) || v + '%';
const signedText = v => oddWord(v) || (v > 0 ? '+' : v < 0 ? '−' : '') + Math.abs(v).toFixed(2).replace('.', ',');
const scoreText = v => 'оценка ' + (oddWord(v) || (v < 0 ? '−' : '') + Math.abs(v).toFixed(2).replace('.', ','));
const metersText = v => oddWord(v) || v.toFixed(v < 10 ? 1 : 0).replace('.', ',') + ' м';

// Строки записаны разницей с прошлой строкой.
function unpack(flat, columns) {
  const data = [];
  const track = {
    get count() { return data.length / columns; },
    get: (row, column) => real(data[row * columns + column]),
    at: tick => lastAt(data.length / columns, row => data[row * columns], tick),
    add(more) {
      for (const v of more) data.push(data.length < columns ? v : v + data[data.length - columns]);
    },
    // Убирает строки, которые сменились раньше tick.
    forget(tick) {
      data.splice(0, Math.max(0, track.at(tick)) * columns);
    },
  };
  track.add(flat);
  return track;
}

function openBattle(film) {
  const perSecond = film.ticks_per_second;
  const words = film.words;
  const option = o => ({
    keep: o[0] === 1, kind: o[1], x: real(o[2]) / 100, y: real(o[3]) / 100, stance: o[4], score: real(o[5]) / 100, text: film.texts[o[6]], targetStance: o[8],
    arguments: Array.from({length: o[7].length / 2}, (_, i) => ({name: words.argument[o[7][2 * i]], weight: real(o[7][2 * i + 1]) / 100})),
  });
  const fighters = film.fighters.map(f => ({
    ...f, body: unpack([], 8), ammo: unpack([], 5), state: unpack([], 10), order: unpack([], 8), lived: unpack([], 17), why: unpack([], 3), asked: unpack([], 6), refused: unpack([], 2), squad: -1, wounds: [], activity: [], known: [], choices: [],
  }));
  film.squads.forEach((s, n) => s.members.forEach(i => { fighters[i].squad = n; }));
  const TRACKS = ['body', 'ammo', 'state', 'order', 'lived', 'why', 'asked', 'refused'], LISTS = ['wounds', 'activity', 'choices'];
  const listAt = (list, tick) => list[lastAt(list.length, i => list[i][0], tick)];
  const marks = [], flights = [];
  const lastShot = new Map();
  let shooters = {tick: null, who: null};

  // Дописывает в конец кусок боя: всю запись сразу или очередное продолжение.
  function take(part) {
    part.fighters.forEach((more, i) => {
      const f = fighters[i];
      for (const name of TRACKS) f[name].add(more[name]);
      for (const name of LISTS) for (const row of more[name]) f[name].push(row);
      // Ноль вместо строки знания: она та же, что на этом месте в прошлый раз.
      for (const k of more.known) {
        const last = f.known[f.known.length - 1];
        f.known.push([k[0], ...[1, 2].map(n => k[n].map((row, at) => (row === 0 ? last[n][at] : row)))]);
      }
      f.events = null;
    });
    for (const f of part.flights) flights.push({tick: f[0], weapon: f[1], x0: f[2] / 100, y0: f[3] / 100, x1: f[4] / 100, y1: f[5] / 100});
    for (const [tick, kind, cause, target, item, x, y, detail] of part.marks) {
      const m = {tick, kind, cause, target, item, x: x / 100, y: y / 100, detail};
      marks.push(m);
      // Запись хранит выстрел и пролёт рядом с бойцом отдельно. Линию между ними проводим сами:
      // к последнему выстрелу того же стрелка из того же оружия за полсекунды до пролёта.
      if (kind === MARK.shot) lastShot.set(cause, m);
      if ((kind === MARK.nearMiss || kind === MARK.hit) && cause >= 0) {
        const shot = lastShot.get(cause);
        if (shot && shot.item === item && tick - shot.tick <= perSecond / 2) m.from = {x: shot.x, y: shot.y};
      }
    }
  }
  take(film);

  const between = (list, from, to) => {
    const tickOf = i => list[i].tick;
    return list.slice(lastAt(list.length, tickOf, from) + 1, lastAt(list.length, tickOf, to) + 1);
  };

  // Важное дописывается по мере боя. until: до какого шага уже разобрано.
  // Страницу открыли посреди боя: кто кого узнал первым и кто первым выстрелил, ей уже неизвестно.
  const late = film.first_tick > 0;
  const important = [];
  const seen = {until: late ? film.first_tick : -1, met: [late, late], shot: [late, late], burst: new Map(), leader: film.squads.map(s => (late ? null : s.members[0])), said: []};
  const crowd = fighters.length > 30;
  const calls = [], called = {until: late ? film.first_tick : -1, last: new Map()};
  let land = null;

  const battle = {
    film, words, fighters, marks, flights, perSecond, lastTick: film.last_tick,
    firstTick: film.first_tick || 0,  // раньше этого шага страница ничего не знает

    // Живой бой: продолжение от программы.
    append(part) {
      battle.highlights();  // прежний кусок разобрать, пока он не смешался с новым
      battle.calls();
      for (const line of part.texts) film.texts.push(line);
      take(part);
      battle.lastTick = part.last_tick;
      battle.highlights();
    },
    // Живой бой: забыть подробности до этого шага, иначе страница копила бы их без конца. Важное остаётся.
    forget(tick) {
      const old = (list, from) => list.splice(0, Math.max(0, lastAt(list.length, i => list[i][0], from)));
      for (const f of fighters) {
        old(f.choices, tick);
        // Последнее решение объясняют место и дело, какими они были перед ним. У выбывшего оно может быть давним.
        const from = f.choices.length ? Math.min(tick, f.choices[0][0] - 1) : tick;
        for (const name of TRACKS) f[name].forget(from);
        for (const list of [f.wounds, f.activity, f.known]) old(list, from);
        f.turns = f.events = null;
      }
      for (const list of [marks, flights]) list.splice(0, lastAt(list.length, i => list[i].tick, tick - 1) + 1);
      battle.firstTick = tick;
    },

    // time может быть дробным: между шагами боец движется плавно. Остальное берётся из последнего шага.
    pose(i, time) {
      const body = fighters[i].body;
      const tick = Math.floor(time);
      const row = Math.max(0, body.at(tick));  // раньше, чем страница знает: самое раннее известное место
      const pose = {
        x: body.get(row, 1) / 100, y: body.get(row, 2) / 100, z: body.get(row, 3) / 100,
        facing: body.get(row, 4) * Math.PI / 180, stance: body.get(row, 5),
        exposed: body.get(row, 6) === 1, condition: body.get(row, 7),
      };
      if (row + 1 < body.count && body.get(row + 1, 0) === tick + 1) {
        const part = time - tick;
        pose.x += (body.get(row + 1, 1) / 100 - pose.x) * part;
        pose.y += (body.get(row + 1, 2) / 100 - pose.y) * part;
      }
      return pose;
    },
    ammo(i, tick) {
      const t = fighters[i].ammo, r = t.at(tick);
      return {loaded: t.get(r, 1), spare: t.get(r, 2), grenades: t.get(r, 3), bandages: t.get(r, 4)};
    },
    state(i, tick) {
      const t = fighters[i].state, r = t.at(tick);
      return {
        suppression: t.get(r, 1), fear: t.get(r, 2), fearStage: t.get(r, 3), fatigue: t.get(r, 4), stress: t.get(r, 5),
        bloodLoss: t.get(r, 6), trust: t.get(r, 7), experience: t.get(r, 8), hoursAwake: t.get(r, 9) / 10,
      };
    },
    order(i, tick) {
      const t = fighters[i].order, r = t.at(tick);
      return {kind: t.get(r, 1), x: t.get(r, 2) / 100, y: t.get(r, 3) / 100, radius: t.get(r, 4) / 100, risk: t.get(r, 5),
        from: t.get(r, 6), reason: t.get(r, 7), since: t.get(r, 0)};  // from -1: дан до боя
    },

    // --- Что велел игрок ---
    asked(i, tick) {
      const t = fighters[i].asked, r = t.at(tick);
      return {kind: t.get(r, 1), x: t.get(r, 2) / 100, y: t.get(r, 3) / 100, risk: t.get(r, 4), word: t.get(r, 5), since: t.get(r, 0)};
    },
    everAsked: i => Array.from({length: fighters[i].asked.count}, (_, r) => fighters[i].asked.get(r, 1)).some(kind => kind !== 0),
    // Услышал ли, делает ли, а если нет, то почему. state: wait ещё неизвестно, yes делает, no нет, null распоряжается командир.
    answer(i, tick) {
      const ask = battle.asked(i, tick), {condition} = battle.pose(i, tick);
      if (condition !== OUT.active) return {state: null, text: words.condition[condition]};
      if (ask.kind === 0) return {state: null, text: 'решает командир'};
      const other = ask.kind === ORDER.rescue && battle.sentInstead(i, tick);
      if (other) return {state: null, text: 'к раненому идёт ' + other + ', дальше решает командир'};
      if (ask.word === WORD.notSaid) return {state: 'wait', text: battle.silence(i, tick)};
      if (ask.word === WORD.tooFar) return {state: 'no', text: 'не услышал, он далеко'};
      if (ask.word === WORD.out) return {state: 'no', text: 'не услышал, ему было не до того'};
      if (ask.word === WORD.heard) return {state: 'wait', text: 'услышал, ещё не взялся' + battle.doubt(i, tick)};
      if (battle.order(i, tick).reason !== REASON.player) return {state: null, text: 'сделал, дальше решает командир'};
      const refused = fighters[i].refused.get(fighters[i].refused.at(tick), 1);
      if (battle.obeys(i, tick) || refused === OBEYING) return {state: 'yes', text: battle.doing(i, tick)};
      const a = battle.activity(i, tick);
      if (a && a.phase === 0 && BUSY.includes(a.kind)) return {state: 'wait', text: 'сейчас ' + ACTS[a.kind]};
      return {state: 'no', text: battle.refusal(i, tick, film.texts[refused]) + battle.doubt(i, tick)};
    },
    // К раненому командир посылает одного. Кого послал вместо этого бойца, или пусто.
    sentInstead(i, tick) {
      if (battle.order(i, tick).reason === REASON.player) return '';
      const ask = battle.asked(i, tick);
      const helper = film.squads[fighters[i].squad].members.find(k => {
        const its = battle.asked(k, tick), o = battle.order(k, tick);
        return k !== i && its.kind === ask.kind && its.x === ask.x && its.y === ask.y && o.kind === ORDER.rescue && o.reason === REASON.player;
      });
      return helper === undefined ? '' : fighters[helper].name;
    },
    doing(i, tick) {
      const o = battle.order(i, tick), pose = battle.pose(i, tick), {kind} = battle.asked(i, tick);
      if (o.kind === ORDER.cover) return kind === ORDER.cover ? 'прикрывает огнём' : 'прикрывает тех, кто идёт';
      if (kind === ORDER.cover) return 'отсюда не достать, меняет место';
      const there = Math.hypot(pose.x - o.x, pose.y - o.y) <= o.radius;
      return there ? (o.kind === ORDER.rescue ? 'у раненого' : 'на месте') : 'идёт';
    },
    // Чем занят на самом деле, двумя словами.
    acts(i, tick) {
      const pose = battle.pose(i, tick), a = battle.activity(i, tick);
      if (pose.condition !== OUT.active) return words.condition[pose.condition];
      const shot = between(marks, tick - 3 * perSecond, tick).some(m => m.kind === MARK.shot && m.cause === i);
      const act = shot ? 'стреляет' : a && a.phase === 0 && ACTS[a.kind];
      if (act && act !== ACTS[0]) return act;
      return words.stance[pose.stance] + (battle.state(i, tick).suppression >= 50 ? ', прижат огнём' : ', смотрит');
    },

    // --- Что предложить игроку, когда он показал место. Первым самое подходящее ---
    // Упавший свой: к нему. Враг или место ближе к врагу, чем к своим: огонь туда. Окоп: держать. Остальное: занять.
    suggest(at, tick, reach) {
      const far = i => {
        const p = battle.pose(i, tick);
        return Math.hypot(p.x - at.x, p.y - at.y);
      };
      const nearest = fits => Math.min(Infinity, ...fighters.map((_, i) => i).filter(fits).map(far));
      const is = (side, condition) => i => fighters[i].side === side && battle.pose(i, tick).condition === condition;
      const own = nearest(is(0, OUT.active)), foe = nearest(is(1, OUT.active)), fallen = nearest(is(0, OUT.down)) <= Math.max(3, reach);
      const first = fallen ? ORDER.rescue : foe <= Math.max(3, reach) || foe < own ? ORDER.cover : battle.isDug(at, Math.min(2, reach)) ? ORDER.hold : ORDER.take;
      return [first, ...[ORDER.hold, ORDER.take, ORDER.cover, ...(fallen ? [ORDER.rescue] : [])].filter(kind => kind !== first)];
    },
    // Окоп или воронка: глубже полуметра, не дальше near метров. Сам окоп уже пальца и мыши.
    isDug(at, near) {
      land ||= battle.heights();
      const {width, height, cell_mm} = film.map, deep = (x, y) => x >= 0 && y >= 0 && x < width && y < height && land[y * width + x] < -50;
      const cell = v => Math.floor(v * 1000 / cell_mm);
      for (let dx = -near; dx <= near; dx += 0.5) {
        for (let dy = -near; dy <= near; dy += 0.5) if (deep(cell(at.x + dx), cell(at.y + dy))) return true;
      }
      return false;
    },

    // --- На что игроку пора посмотреть: враг замечен, свой ранен, враг в окопе. Не исполняет приказ: refusing ---
    calls() {
      if (called.until >= battle.lastTick) return calls;
      const after = called.until, fresh = [];
      called.until = battle.lastTick;
      const own = fighters.map((_, i) => i).filter(i => fighters[i].side === 0);
      for (const i of own) {
        const f = fighters[i];
        for (let r = Math.max(1, f.body.at(after) + 1); r < f.body.count; ++r) {
          if (f.body.get(r, 7) > f.body.get(r - 1, 7)) fresh.push({tick: f.body.get(r, 0), who: i, kind: 'down', text: f.name + ': ' + words.condition[f.body.get(r, 7)]});
        }
        for (const [tick, contacts] of f.known) {
          const foe = tick > after && contacts.find(c => c[1] === 1 && real(c[5]) >= 50);
          if (foe) fresh.push({tick, who: i, kind: 'foe', text: f.name + ' заметил врага', x: real(foe[2]) / 100, y: real(foe[3]) / 100});
        }
      }
      for (const m of between(marks, after, Infinity)) {
        const hurt = m.kind === MARK.hit && fighters[m.target].side === 0 && battle.pose(m.target, Math.max(0, m.tick - 1)).condition === OUT.active;
        if (hurt && battle.pose(m.target, m.tick).condition === OUT.active) fresh.push({tick: m.tick, who: m.target, kind: 'hurt' + m.target, text: fighters[m.target].name + ' ранен: ' + words.region[m.detail]});
      }
      film.squads.forEach((s, n) => fighters[s.members[0]].side === 0 && battle.spokenReasons(n, after).forEach(o => fresh.push({tick: o.tick, who: o.from, kind: 'breach', text: 'Враг в нашем окопе', x: o.x, y: o.y})));
      fresh.sort((a, b) => a.tick - b.tick);
      for (const c of fresh) {
        // Одно и то же без перерыва это одна весть. О враге заново, когда о нём полминуты ничего не было.
        const last = called.last.get(c.kind);
        called.last.set(c.kind, c.tick);
        if (c.kind !== 'down' && last !== undefined && c.tick - last < (c.kind === 'foe' ? 30 : 15) * perSecond) continue;
        calls.push({...battle.place(c.who, c.tick), ...c});
      }
      return calls;
    },
    place(i, tick) {
      const {x, y} = battle.pose(i, tick);
      return {x, y};
    },
    // Когда командир велел перекрыть окоп или выбить из него: значит, враг внутри.
    spokenReasons(squad, after) {
      return film.squads[squad].members.flatMap(i => {
        const t = fighters[i].order, list = [];
        for (let r = Math.max(0, t.at(after) + 1); r < t.count; ++r) {
          const o = battle.order(i, t.get(r, 0));
          if (o.reason === REASON.seal || o.reason === REASON.throwOut) list.push({tick: o.since, from: o.from, x: o.x, y: o.y});
        }
        return list;
      });
    },
    // Кто уже восемь секунд не делает того, что велел игрок.
    refusing(who, tick) {
      const before = Math.max(battle.firstTick, tick - 8 * perSecond);
      return who.filter(i => battle.asked(i, tick).since === battle.asked(i, before).since && battle.answer(i, tick).state === 'no' && battle.answer(i, before).state === 'no');
    },

    // Почему командир ещё не передал слова игрока.
    silence(i, tick) {
      const leader = battle.commander(fighters[i].squad, tick);
      if (battle.pose(leader, tick).condition !== OUT.active) return 'передать некому: командир выбыл, другой ещё не отозвался';
      return battle.state(leader, tick).fearStage === 2 ? 'командир от страха молчит' : 'командир сейчас передаст';
    },
    // Причина его же словами: чем ему не понравился сам приказ, а если он о нём и не думал, то чем занят.
    refusal(i, tick, said) {
      const choice = battle.choice(i, battle.choiceIndex(i, tick));
      if (!choice) return 'ещё ничего не решал';
      const {kind} = battle.order(i, tick);
      if (said) return (kind === ORDER.cover ? 'не стреляет: ' : 'не идёт: ') + said.slice(said.indexOf(': ') + 2);
      return 'занят другим: «' + (choice.chosen.text || 'причина не записана') + '»';
    },
    // Страх и недоверие: из-за них приказ слышат, а берутся за него нехотя.
    doubt(i, tick) {
      const s = battle.state(i, tick);
      return (s.fearStage > 0 ? '. Ему страшно, ' + words.fear[s.fearStage] : '') + (s.trust < 50 ? '. Командиру верит мало' : '');
    },

    // Сила каждого пережитого, по порядку words.moment.
    lived(i, tick) {
      const t = fighters[i].lived, r = t.at(tick);
      return words.moment.map((_, k) => t.get(r, 1 + k));
    },
    // Что осталось от прошлых боёв, так же.
    past(i, tick) {
      const t = fighters[i].lived, r = t.at(tick);
      return words.moment.map((_, k) => t.get(r, 1 + words.moment.length + k));
    },
    // Чем замысел командира не такой, как у среднего человека. Пусто: таким же был бы.
    motive(i, tick) {
      const t = fighters[i].why, r = t.at(tick), motive = t.get(r, 1);
      return motive ? ' (' + words.motive[motive] + (motive === words.motive.length - 1 ? words.moment[t.get(r, 2)] : '') + ')' : '';
    },

    // --- Отделение. Кто командует и у кого какой приказ, видно по услышанным приказам ---
    // Командует тот, кого услышали последним, а пока никого, первый по старшинству.
    commander(squad, tick) {
      const {members} = film.squads[squad];
      let last = null;
      for (const i of members) {
        const o = battle.order(i, tick);
        if (o.from >= 0 && (!last || o.since > last.since)) last = o;
      }
      return last ? last.from : members[0];
    },
    // Приказ одним словом. Рывок это «занять», когда командир счёл, что враг притих.
    orderWord: o => (o.kind === ORDER.take ? (o.reason === REASON.enemyQuiet ? RUSH : 'идти к месту') : words.order[o.kind]),
    // Что велено бойцу отделения: cover прикрывать, go идти, null остальное. Делает ли он это, видно по его решению.
    role(i, tick) {
      if (fighters[i].squad < 0 || battle.pose(i, tick).condition !== OUT.active) return null;
      const {kind} = battle.order(i, tick);
      return kind === ORDER.cover ? 'cover' : kind === 0 || kind === ORDER.hold ? null : 'go';
    },
    // Кто за последние пять секунд стрелял, имея приказ прикрывать.
    shooters(tick) {
      if (shooters.tick !== tick) {
        const shots = between(marks, tick - 5 * perSecond, tick).filter(m => m.kind === MARK.shot && m.cause >= 0 && battle.order(m.cause, m.tick).kind === ORDER.cover);
        shooters = {tick, who: new Set(shots.map(m => m.cause))};
      }
      return shooters.who;
    },
    // Делает ли боец то, что велено, насколько это видно из записи. Прикрывать: стрелял. Идти: на месте или
    // бежит туда, а не в укрытие по дороге. Почему не делает, объясняет его решение, а отказ это или помеха, запись не говорит.
    obeys(i, tick) {
      const o = battle.order(i, tick);
      if (o.kind === ORDER.cover) return battle.shooters(tick).has(i);
      const pose = battle.pose(i, tick), a = battle.activity(i, tick);
      const left = p => Math.hypot(p.x - o.x, p.y - o.y);
      return left(a !== null && a.kind === MOVE && a.phase === 0 ? a : pose) <= o.radius;  // уходящий с места уже не на месте
    },
    whyOrder: reason => (reason === REASON.none ? 'не названа' : words.why_order[reason]),
    // Кому что велено, одинаковые приказы вместе. done: делают, not: нет. deaf: последнего приказа не услышал. out: выбыли.
    groups(squad, tick) {
      const groups = new Map(), out = [], deaf = [];
      for (const i of film.squads[squad].members) {
        if (battle.pose(i, tick).condition !== OUT.active) {
          out.push(i);
          continue;
        }
        const o = battle.order(i, tick), word = battle.orderWord(o), key = word + o.reason;
        if (!groups.has(key)) groups.set(key, {word, role: battle.role(i, tick), reason: o.from < 0 ? null : battle.whyOrder(o.reason) + battle.motive(i, tick), who: [], done: [], not: []});
        const group = groups.get(key);
        group.who.push(i);
        if (o.kind !== 0) group[battle.obeys(i, tick) ? 'done' : 'not'].push(i);
        // Неуслышанное командир повторяет раз в десять секунд: старше двенадцати уже не новость.
        if (between(marks, tick - 12 * perSecond, tick).some(m => m.kind === MARK.unheard && m.target === i && m.tick >= o.since)) deaf.push(i);
      }
      return {groups: [...groups.values()], out, deaf};
    },
    // Чем заняты те, кто приказа не делает, их же словами. Одинаковое вместе.
    insteadText(who, tick) {
      const reasons = new Map();
      for (const i of who) {
        const choice = battle.choice(i, battle.choiceIndex(i, tick));
        const text = !choice ? 'ещё ничего не решал' : choice.chosen.text || 'причина не записана';
        reasons.set(text, [...(reasons.get(text) || []), i]);
      }
      return [...reasons].map(([text, same]) => battle.names(same) + ' «' + text + '»').join('; ');
    },
    // Приказы, услышанные позже after, по времени: одно и то же нескольким бойцам это один приказ.
    spoken(squad, after) {
      const list = new Map();
      for (const i of film.squads[squad].members) {
        const t = fighters[i].order;
        for (let r = Math.max(0, t.at(after) + 1); r < t.count; ++r) {
          const o = battle.order(i, t.get(r, 0));
          if (o.from < 0) continue;
          const key = [o.since, o.from, battle.orderWord(o), o.reason].join();
          if (!list.has(key)) list.set(key, {tick: o.since, from: o.from, word: battle.orderWord(o), why: battle.whyOrder(o.reason) + battle.motive(i, o.since), who: []});
          list.get(key).who.push(i);
        }
      }
      return [...list.values()].sort((a, b) => a.tick - b.tick);
    },
    wounds(i, tick) {
      return (listAt(fighters[i].wounds, tick) || [0]).slice(1).map(w => ({region: w[0], severity: real(w[1]), bleeding: real(w[2])}));
    },
    activity(i, tick) {
      const a = listAt(fighters[i].activity, tick);
      if (!a) return null;  // страницу живого боя открыли позже
      const route = [];
      for (let k = 0; k < a[6].length; k += 2) route.push({x: a[6][k] / 100, y: a[6][k + 1] / 100});
      return {since: a[0], kind: a[1], x: real(a[2]) / 100, y: real(a[3]) / 100, stance: a[4], phase: a[5], route};
    },
    known(i, tick) {
      const k = listAt(fighters[i].known, tick) || [0, [], []];
      return {
        contacts: k[1].map(c => ({
          subject: c[0], side: c[1], x: real(c[2]) / 100, y: real(c[3]) / 100, error: real(c[4]) / 100, confidence: real(c[5]),
          noticed: c[6], condition: c[7], stance: c[8],
        })),
        threats: k[2].map(t => ({
          name: t[0] < 0 ? 'Непонятная угроза' : words.threat[t[0]], direction: real(t[1]) * Math.PI / 180,
          error: real(t[2]) * Math.PI / 180, confidence: real(t[3]), danger: real(t[4]), seconds: t[5] === MISSING ? null : real(t[5]) / 10,
          respond: words.respond[t[6]], savedBy: words.protection.filter((_, p) => (t[7] >> p) & 1),
          source: t[8] !== MISSING ? {x: real(t[8]) / 100, y: real(t[9]) / 100} : null,
        })),
      };
    },

    choiceIndex: (i, tick) => lastAt(fighters[i].choices.length, k => fighters[i].choices[k][0], tick),
    choice(i, index) {
      const c = fighters[i].choices[index];
      return c && {tick: c[0], chosen: option(c[1]), rejected: c[2].map(option)};
    },
    // Ближайшее решение после tick (step 1) или до него (step -1). who = null: любого бойца.
    // «Продолжаю начатое» тоже решение, но перемотка останавливается только там, где поступок или причина новые.
    nextChoice(who, tick, step) {
      let best = null;
      for (let i = 0; i < fighters.length; ++i) {
        if (who !== null && who !== i) continue;
        const turns = battle.turns(i);
        const k = step > 0 ? lastAt(turns.length, n => turns[n].tick, tick) + 1 : lastAt(turns.length, n => turns[n].tick, tick - 1);
        if (!turns[k]) continue;
        if (best === null || (step > 0 ? turns[k].tick < best : turns[k].tick > best)) best = turns[k].tick;
      }
      return best;
    },
    // Решения, где поступок или причина новые. times: сколько решений подряд об одном и том же.
    turns(i) {
      const f = fighters[i];
      if (!f.turns) {
        f.turns = [];
        f.turned = 0;  // сколько решений уже разобрано
      }
      for (; f.turned < f.choices.length; ++f.turned) {
        const index = f.turned, c = f.choices[index];
        const last = f.turns[f.turns.length - 1];
        if (last && c[1][0] === 1 && last.text === film.texts[c[1][6]]) ++last.times;
        else f.turns.push({tick: c[0], index, text: film.texts[c[1][6]], times: 1});
      }
      return f.turns;
    },
    // Что случилось с бойцом, словами. Одинаковое в пределах двух секунд склеено.
    events(i) {
      const f = fighters[i];
      if (f.events) return f.events;
      const lines = [];
      const add = (tick, text, glue) => {
        const same = glue && lines.findLast(l => l.what === text);
        if (same && tick - same.until <= 2 * perSecond) {
          same.until = tick;
          ++same.times;
        } else lines.push({tick, until: tick, what: text, times: 1});
      };
      const item = m => (m.item < 0 ? 'неизвестно что' : words.weapon[m.item]);
      for (const m of marks) {
        if (m.target === i && m.kind === MARK.nearMiss) add(m.tick, 'Прошло рядом: ' + item(m), true);
        else if (m.target === i && m.kind === MARK.hit) add(m.tick, 'Ранение: ' + words.region[m.detail] + ', ' + item(m), false);
        else if (m.target === i && m.kind === MARK.selfAid) add(m.tick, 'Перевязался', false);
        else if (m.target === i && m.kind === MARK.unheard) add(m.tick, 'Не услышал приказ: ' + words.order[m.item] + (m.detail ? ', не в строю' : ', далеко'), false);
        else if (m.cause === i && m.kind === MARK.shot) add(m.tick, 'Стреляет: ' + item(m), true);
        else if (m.cause === i && m.kind === MARK.explosion) add(m.tick, 'Взрыв: ' + item(m), false);
        else if (m.cause === i && m.kind === MARK.reload) add(m.tick, 'Перезаряжает', true);
        else if (m.cause === i && m.kind === MARK.voice) add(m.tick, 'Кричит', true);
      }
      for (const o of f.squad < 0 ? [] : battle.spoken(f.squad, battle.firstTick - 1)) {
        if (o.from === i) add(o.tick, 'Приказал: ' + o.word + '. Кому: ' + battle.names(o.who) + '. Причина: ' + o.why, false);
        else if (o.who.includes(i)) add(o.tick, 'Услышал приказ: ' + o.word + '. Командир ' + fighters[o.from].name + ', причина: ' + o.why, false);
      }
      const changes = (track, column, names) => {
        for (let r = 1; r < track.count; ++r) {
          if (track.get(r, column) !== track.get(r - 1, column)) add(track.get(r, 0), names(track.get(r, column)), false);
        }
      };
      changes(f.body, 7, v => 'Теперь ' + words.condition[v]);
      changes(f.state, 3, v => 'Страх: ' + words.fear[v]);
      lines.sort((a, b) => a.tick - b.tick);
      f.events = lines.map(l => ({tick: l.tick, text: l.what + (l.times > 1 ? ', раз: ' + l.times : '')}));
      return f.events;
    },

    // Важное за весь бой по времени: кто первым узнал врага, первый выстрел каждой стороны, раны, потери, срывы.
    highlights() {
      if (seen.until >= battle.lastTick) return important;
      const after = seen.until, list = [];
      seen.until = battle.lastTick;
      const fresh = between(marks, after, Infinity);
      const add = (tick, who, text) => list.push({tick, who, side: fighters[who].side, text, start: text});  // start: что было известно в сам миг
      for (const side of [0, 1]) {
        // Узнал: боец решил, что это враг. Мог и ошибиться, тогда страница так и пишет. Стрелять по неопознанному могли и раньше.
        let first = null;
        fighters.forEach((f, i) => {
          if (seen.met[side] || f.side !== side) return;
          const k = f.known.find(row => row[0] > after && row[1].some(c => c[1] >= 0 && c[1] !== side));
          if (k && (first === null || k[0] < first.tick)) first = {tick: k[0], who: i, subject: k[1].find(c => c[1] >= 0 && c[1] !== side)[0]};
        });
        if (first) {
          const foe = fighters[first.subject];
          add(first.tick, first.who, 'Впервые узнал врага: ' + (!foe ? 'враг, кто именно, не знает' : foe.name + (foe.side === side ? ', но это свой' : '')));
          seen.met[side] = true;
        }
        const shot = !seen.shot[side] && fresh.find(m => m.kind === MARK.shot && m.cause >= 0 && fighters[m.cause].side === side);
        seen.shot[side] ||= !!shot;
        if (shot) add(shot.tick, shot.cause, 'Первый выстрел стороны: ' + (shot.item < 0 ? 'неизвестно что' : words.weapon[shot.item]));
      }
      // Очередь или осколки: одинаковое не дальше двух секунд друг от друга это одна строка.
      const put = (key, tick, who, text, total, own = false) => {
        const last = seen.burst.get(key);
        if (last && tick - last.until <= 2 * perSecond) {
          last.until = tick;
          last.line.text = last.line.start + total + ++last.times;
          return;
        }
        add(tick, who, text());
        const line = list[list.length - 1];
        line.own = own;  // попал в своего, на странице выделено
        seen.burst.set(key, {line, until: tick, times: 1});
      };
      for (const m of fresh) {
        // Попадания в убитого не считаются.
        if (m.kind !== MARK.hit || battle.pose(m.target, Math.max(0, m.tick - 1)).condition === OUT.dead) continue;
        put(String(m.target), m.tick, m.target, () => 'Ранение: ' + words.region[m.detail], ', всего ран: ');
        if (m.cause < 0 || m.cause === m.target || fighters[m.cause].side !== fighters[m.target].side) continue;
        put(m.cause + '>' + m.target, m.tick, m.cause, () => {
          const idea = battle.known(m.cause, m.tick).contacts.find(c => c.subject === m.target);
          return 'Попал в своего: ' + fighters[m.target].name + ' (' + (!idea ? 'не знал, что это он' : idea.side < 0 ? 'не понял, чей он'
            : idea.side === fighters[m.cause].side ? 'знал, что свой' : 'принял за врага') + ')';
        }, ', всего попаданий: ', true);
      }
      fighters.forEach((f, i) => {
        for (let r = Math.max(1, f.body.at(after) + 1); r < f.body.count; ++r) {
          const now = f.body.get(r, 7);
          if (now !== f.body.get(r - 1, 7)) add(f.body.get(r, 0), i, 'Теперь ' + words.condition[now]);
        }
        for (let r = Math.max(1, f.state.at(after) + 1); r < f.state.count; ++r) {
          const now = f.state.get(r, 3);
          if (now > f.state.get(r - 1, 3)) add(f.state.get(r, 0), i, 'Срыв: ' + words.fear[now]);
        }
        // Голос командира звучит всё время, в события он не идёт.
        for (let r = Math.max(1, f.lived.at(after) + 1); r < (crowd ? 0 : f.lived.count); ++r) {
          words.moment.slice(0, -1).forEach((word, k) => f.lived.get(r, 1 + k) >= f.lived.get(r - 1, 1 + k) + 5 && add(f.lived.get(r, 0), i, 'Пережил: ' + word));
        }
      });
      // В большом бою приказов сотни, они заслонили бы всё остальное. Там они видны в отделении.
      film.squads.forEach((_, n) => {
        for (const o of crowd ? [] : battle.spoken(n, after)) {
          if (seen.leader[n] !== null && seen.leader[n] !== o.from) add(o.tick, o.from, 'Теперь командует отделением');
          seen.leader[n] = o.from;
          // Повторы и «снова прикрывать» после рывка не новость.
          const again = o.word === seen.said[n] || (o.word === words.order[ORDER.cover] && seen.said[n] === RUSH);
          if (again && o.word !== RUSH) continue;
          seen.said[n] = o.word;
          add(o.tick, o.from, 'Приказал: ' + o.word + '. Кому: ' + battle.names(o.who) + '. Причина: ' + o.why);
          list[list.length - 1].start = 'Приказал: ' + o.word;
        }
      });
      list.sort((a, b) => a.tick - b.tick);
      for (const h of list) (fighters[h.who].important ||= []).push(h);
      for (const h of list) important.push(h);
      return important;
    },
    // Последнее важное с бойцом за span шагов до tick, или undefined.
    recent(i, tick, span) {
      battle.highlights();
      const own = fighters[i].important || [];
      const last = own[lastAt(own.length, k => own[k].tick, tick)];
      return last && tick - last.tick < span ? last : undefined;
    },
    // Счёт стороны. hurt: ранены, но в строю.
    tally(side, tick) {
      const sum = {all: 0, active: 0, hurt: 0, down: 0, dead: 0};
      fighters.forEach((f, i) => {
        if (f.side !== side) return;
        const condition = f.body.get(f.body.at(tick), 7);
        ++sum.all;
        ++sum[condition === OUT.dead ? 'dead' : condition === OUT.down ? 'down' : 'active'];
        if (condition === OUT.active && battle.wounds(i, tick).length) ++sum.hurt;
      });
      return sum;
    },

    names: who => who.map(i => fighters[i].name).join(', '),

    // --- Слова о бойце, одинаковые в списке, колонке и на карте ---
    // «в 12 м на северо-восток»: два похожих варианта иначе не различить.
    whereText(from, to) {
      const dx = to.x - from.x, dy = to.y - from.y, far = Math.hypot(dx, dy);
      if (oddWord(dx) || oddWord(dy)) return 'место: не число';
      if (far < 0.5) return 'здесь же';
      const sides = ['восток', 'северо-восток', 'север', 'северо-запад', 'запад', 'юго-запад', 'юг', 'юго-восток'];
      return 'в ' + metersText(far) + ' на ' + sides[(Math.round(Math.atan2(dy, dx) / (Math.PI / 4)) + 8) % 8];
    },
    hasTarget: kind => ACTION_WITH_TARGET.includes(kind),
    optionText(i, tick, o) {
      const name = words.action[o.kind];
      return name.charAt(0).toUpperCase() + name.slice(1) + (o.kind === 2 ? ': ' + words.stance[o.stance] : '') +
        (battle.hasTarget(o.kind) ? ', ' + battle.whereText(battle.pose(i, tick), o) : '') +
        (o.targetStance >= 0 ? ', поза цели: ' + words.stance[o.targetStance] : '');
    },
    chosenText(i, index) {
      const {tick, chosen} = battle.choice(i, index);
      if (!chosen.keep) return battle.optionText(i, tick, chosen);
      // Продолжать можно только то, что ещё шло перед решением. Иначе боец просто ждёт следующей очереди.
      const before = battle.activity(i, Math.max(0, tick - 1));
      if (!before) return 'Продолжает то, что начал раньше';
      return before.phase === 0 ? 'Продолжает начатое: ' + words.action[before.kind]
        : 'Ничего нового, ждёт. Прошлое дело: ' + words.action[before.kind] + ' (' + words.phase[before.phase] + ')';
    },
    whyTitle(i, tick) {
      const c = battle.choice(i, battle.choiceIndex(i, tick));
      const title = battle.pose(i, tick).condition === OUT.active ? 'Почему' : 'Последнее решение';
      return title + (c ? ', решил в ' + battle.clock(c.tick) : '');
    },
    // Что боец думает о человеке и в чём ошибается. wrong: принял врага за своего или наоборот.
    contactView(i, c, tick) {
      const truth = c.subject >= 0 ? fighters[c.subject] : null;
      const wrong = truth !== null && c.side >= 0 && c.side !== truth.side;
      const ago = Math.max(0, Math.round((tick - c.noticed) / perSecond));
      let text = (truth ? truth.name : 'Кто-то неизвестный') + ': ' +
        (c.side < 0 ? 'не понял, свой или чужой' : c.side === fighters[i].side ? 'считает своим' : 'считает врагом');
      if (wrong) text += ', а это ' + (truth.side === fighters[i].side ? 'свой' : 'враг');
      if (c.condition >= 0) {
        text += '. Думает, что он ' + words.condition[c.condition];
        const now = truth && battle.pose(c.subject, tick).condition;
        if (truth && now !== c.condition) text += ', а он ' + words.condition[now];
      }
      if (c.stance >= 0) text += '. Поза, которую запомнил: ' + words.stance[c.stance];
      text += '. Заметил ' + (ago < 1 ? 'сейчас' : ago + ' с назад') + ', место с точностью ' + metersText(c.error) +
        ', уверен на ' + percentText(c.confidence);
      return {text, wrong, friend: c.side === fighters[i].side};
    },
    threatText(i, t, tick) {
      return t.name + ': уверен на ' + percentText(t.confidence) + ', опасность ' + percentText(t.danger) +
        (t.source ? '. Думает, что источник ' + battle.whereText(battle.pose(i, tick), t.source) : '. Где источник, не знает') +
        '. Времени ' + (t.seconds === null ? 'не знает сколько' : oddWord(t.seconds) || String(t.seconds).replace('.', ',') + ' с') +
        '. Спасает: ' + (t.savedBy.join(', ') || 'не записано') + '. Ответить: ' + t.respond;
    },
    orderText(i, tick) {
      const o = battle.order(i, tick);
      const name = words.order[o.kind];
      return name.charAt(0).toUpperCase() + name.slice(1) + (o.kind === 0 ? '' :
        ': место ' + battle.whereText(battle.pose(i, tick), o) + ', радиус ' + metersText(o.radius) + '. Предел риска: ' + words.risk[o.risk]);
    },

    orderWhy(i, tick) {
      const o = battle.order(i, tick);
      return o.from < 0 ? 'Дан до боя' : 'Приказал ' + fighters[o.from].name + ' в ' + battle.clock(o.since) + '. Причина: ' + battle.whyOrder(o.reason) + battle.motive(i, tick);
    },

    marksBetween: (from, to) => between(marks, from, to),  // позже from, не позже to
    flightsBetween: (from, to) => between(flights, from, to),

    heights() {
      const {width, height, heights} = film.map;
      const result = new Int16Array(width * height);
      let at = 0;
      for (let k = 0; k < heights.length; k += 2) {
        result.fill(Math.max(-32768, Math.min(32767, heights[k])), at, at + heights[k + 1]);
        at += heights[k + 1];
      }
      return result;
    },
    clock(tick) {
      const seconds = Math.floor(tick / perSecond);
      return Math.floor(seconds / 60) + ':' + String(seconds % 60).padStart(2, '0');
    },
  };
  return battle;
}

if (typeof module !== 'undefined') module.exports = {openBattle, lastAt, unpack, percentText, signedText, scoreText, MARK, OUT, ORDER};
