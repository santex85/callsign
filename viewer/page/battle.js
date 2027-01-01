// Бой из записи: что было в любой миг. Здесь только счёт, без рисования.
'use strict';

const MARK = {shot: 0, nearMiss: 1, hit: 2, explosion: 3, incoming: 4, voice: 5, reload: 6, selfAid: 7, flare: 8};
const OUT = {active: 0, down: 1, dead: 2};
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
  const data = Float64Array.from(flat);
  for (let i = columns; i < data.length; ++i) data[i] += data[i - columns];
  const count = data.length / columns;
  return {
    count,
    get: (row, column) => real(data[row * columns + column]),
    at: tick => lastAt(count, row => data[row * columns], tick),
  };
}

function openBattle(film) {
  const perSecond = film.ticks_per_second;
  const words = film.words;
  const option = o => ({
    keep: o[0] === 1, kind: o[1], x: real(o[2]) / 100, y: real(o[3]) / 100, stance: o[4], score: real(o[5]) / 100, text: film.texts[o[6]], targetStance: o[8],
    arguments: Array.from({length: o[7].length / 2}, (_, i) => ({name: words.argument[o[7][2 * i]], weight: real(o[7][2 * i + 1]) / 100})),
  });
  const fighters = film.fighters.map(f => ({
    ...f, body: unpack(f.body, 8), ammo: unpack(f.ammo, 5), state: unpack(f.state, 10), order: unpack(f.order, 6),
  }));
  // Ноль вместо строки знания: она та же, что на этом месте в прошлый раз.
  for (const f of fighters) {
    f.known.forEach((k, n) => {
      for (const part of [1, 2]) k[part].forEach((row, i) => { if (row === 0) k[part][i] = f.known[n - 1][part][i]; });
    });
  }
  const listAt = (list, tick) => list[lastAt(list.length, i => list[i][0], tick)];
  const marks = film.marks.map(m => ({tick: m[0], kind: m[1], cause: m[2], target: m[3], item: m[4], x: m[5] / 100, y: m[6] / 100, detail: m[7]}));
  const flights = film.flights.map(f => ({tick: f[0], weapon: f[1], x0: f[2] / 100, y0: f[3] / 100, x1: f[4] / 100, y1: f[5] / 100}));

  // Запись хранит выстрел и пролёт рядом с бойцом отдельно. Линию между ними проводим сами:
  // к последнему выстрелу того же стрелка из того же оружия за полсекунды до пролёта.
  const lastShot = new Map();
  for (const m of marks) {
    if (m.kind === MARK.shot) lastShot.set(m.cause, m);
    if ((m.kind === MARK.nearMiss || m.kind === MARK.hit) && m.cause >= 0) {
      const shot = lastShot.get(m.cause);
      if (shot && shot.item === m.item && m.tick - shot.tick <= perSecond / 2) m.from = {x: shot.x, y: shot.y};
    }
  }

  const between = (list, from, to) => {
    const tickOf = i => list[i].tick;
    return list.slice(lastAt(list.length, tickOf, from) + 1, lastAt(list.length, tickOf, to) + 1);
  };

  const battle = {
    film, words, fighters, marks, flights, perSecond, lastTick: film.last_tick,

    // time может быть дробным: между шагами боец движется плавно. Остальное берётся из последнего шага.
    pose(i, time) {
      const body = fighters[i].body;
      const tick = Math.floor(time);
      const row = body.at(tick);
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
      return {kind: t.get(r, 1), x: t.get(r, 2) / 100, y: t.get(r, 3) / 100, radius: t.get(r, 4) / 100, risk: t.get(r, 5)};
    },
    wounds(i, tick) {
      return (listAt(fighters[i].wounds, tick) || [0]).slice(1).map(w => ({region: w[0], severity: real(w[1]), bleeding: real(w[2])}));
    },
    activity(i, tick) {
      const a = listAt(fighters[i].activity, tick);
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
      if (f.turns) return f.turns;
      f.turns = [];
      f.choices.forEach((c, index) => {
        const last = f.turns[f.turns.length - 1];
        if (last && c[1][0] === 1 && last.text === film.texts[c[1][6]]) ++last.times;
        else f.turns.push({tick: c[0], index, text: film.texts[c[1][6]], times: 1});
      });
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
        else if (m.cause === i && m.kind === MARK.shot) add(m.tick, 'Стреляет: ' + item(m), true);
        else if (m.cause === i && m.kind === MARK.explosion) add(m.tick, 'Взрыв: ' + item(m), false);
        else if (m.cause === i && m.kind === MARK.reload) add(m.tick, 'Перезаряжает', true);
        else if (m.cause === i && m.kind === MARK.voice) add(m.tick, 'Кричит', true);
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
      if (battle.important) return battle.important;
      const list = [];
      const add = (tick, who, text) => list.push({tick, who, side: fighters[who].side, text, start: text});  // start: что было известно в сам миг
      for (const side of [0, 1]) {
        // Узнал: боец решил, что это враг. Мог и ошибиться, тогда страница так и пишет. Стрелять по неопознанному могли и раньше.
        let first = null;
        fighters.forEach((f, i) => {
          if (f.side !== side) return;
          const k = f.known.find(row => row[1].some(c => c[1] >= 0 && c[1] !== side));
          if (k && (first === null || k[0] < first.tick)) first = {tick: k[0], who: i, subject: k[1].find(c => c[1] >= 0 && c[1] !== side)[0]};
        });
        if (first) {
          const seen = fighters[first.subject];
          add(first.tick, first.who, 'Впервые узнал врага: ' + (!seen ? 'враг, кто именно, не знает' : seen.name + (seen.side === side ? ', но это свой' : '')));
        }
        const shot = marks.find(m => m.kind === MARK.shot && m.cause >= 0 && fighters[m.cause].side === side);
        if (shot) add(shot.tick, shot.cause, 'Первый выстрел стороны: ' + (shot.item < 0 ? 'неизвестно что' : words.weapon[shot.item]));
      }
      // Очередь или осколки: одинаковое не дальше двух секунд друг от друга это одна строка.
      const burst = new Map();
      const put = (key, tick, who, text, total, own = false) => {
        const last = burst.get(key);
        if (last && tick - last.until <= 2 * perSecond) {
          last.until = tick;
          last.line.text = last.line.start + total + ++last.times;
          return;
        }
        add(tick, who, text());
        const line = list[list.length - 1];
        line.own = own;  // попал в своего, на странице выделено
        burst.set(key, {line, until: tick, times: 1});
      };
      for (const m of marks) {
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
        for (let r = 1; r < f.body.count; ++r) {
          const now = f.body.get(r, 7);
          if (now !== f.body.get(r - 1, 7)) add(f.body.get(r, 0), i, 'Теперь ' + words.condition[now]);
        }
        for (let r = 1; r < f.state.count; ++r) {
          const now = f.state.get(r, 3);
          if (now > f.state.get(r - 1, 3)) add(f.state.get(r, 0), i, 'Срыв: ' + words.fear[now]);
        }
      });
      list.sort((a, b) => a.tick - b.tick);
      for (const h of list) (fighters[h.who].important ||= []).push(h);
      battle.important = list;
      return list;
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

if (typeof module !== 'undefined') module.exports = {openBattle, lastAt, unpack, percentText, signedText, scoreText, MARK, OUT};
