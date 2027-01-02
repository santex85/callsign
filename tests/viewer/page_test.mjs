// Страница целиком: записать учебный бой, собрать страницу и спросить её счётную часть о том, что в бою было.
// Запуск: node page_test.mjs callsign_record_sample callsign_view ПАПКА_DATA

import assert from 'node:assert/strict';
import {execFileSync} from 'node:child_process';
import {mkdtempSync, readFileSync, rmSync} from 'node:fs';
import {tmpdir} from 'node:os';
import {join} from 'node:path';
import vm from 'node:vm';

const [recorder, viewer, data] = process.argv.slice(2);
const folder = mkdtempSync(join(tmpdir(), 'callsign_page_'));
let html;
try {
  execFileSync(recorder, [data, join(folder, 'бой.battle')]);
  execFileSync(viewer, [join(folder, 'бой.battle'), '--note', 'учебный']);
  html = readFileSync(join(folder, 'бой.html'), 'utf8');
} finally {
  rmSync(folder, {recursive: true});
}

assert.doesNotMatch(html, /(src|href)=|https?:|@import|url\(/, 'страница не должна ничего брать снаружи');
const scripts = [...html.matchAll(/<script[^>]*>([\s\S]*?)<\/script>/g)].map(m => m[1]);
assert.equal(scripts.length, 3);
const film = JSON.parse(scripts[0]);
new vm.Script(scripts[2]);  // рисование здесь не запустить, но ошибку в записи кода видно

const module = {exports: {}};
vm.runInThisContext('(function (module) {' + scripts[1] + '\n})')(module);
const {openBattle, unpack, lastAt, percentText, signedText, scoreText, MARK} = module.exports;

// Счёт на данных, посчитанных вручную.
const track = unpack([0, 5, 3, 1, 4, -6], 2);
assert.deepEqual([0, 2, 3, 6, 7, 99].map(t => track.get(track.at(t), 1)), [5, 5, 6, 6, 0, 0]);
assert.equal(track.at(-1), -1);
assert.equal(lastAt(0, () => 0, 5), -1);

const battle = openBattle(film);
const second = s => s * battle.perSecond;
const number = name => battle.fighters.findIndex(f => f.name === name);
const why = (name, s) => battle.choice(number(name), battle.choiceIndex(number(name), second(s)));

assert.equal(film.note, 'учебный');
assert.equal(film.file, 'бой.battle');
assert.equal(battle.clock(battle.lastTick), '2:00');
assert.equal(battle.heights().length, 400 * 400);
// Дно окопа у левой ячейки 1,1 м, вершина кучи 1,5 м. Клетка 25 см.
assert.equal(battle.heights()[34 * 4 * 400 + 66 * 4], -110);
assert.equal(battle.heights()[Math.floor(61.4 * 4) * 400 + 44 * 4], 150);

assert.equal(why('Б', 75).chosen.text, 'При свете их хорошо видно, стреляю');
assert.equal(why('Б', 75).rejected[0].text, 'Стоять без дела опаснее');
assert.equal(why('Б', 75).chosen.arguments[0].name, 'что знает');
assert.equal(battle.words.action[battle.activity(number('Б'), second(75)).kind], 'стрелять');
assert.equal(battle.wounds(number('В'), second(39)).length, 0);
assert.equal(battle.wounds(number('В'), second(41))[0].bleeding, 40);
assert.equal(battle.wounds(number('В'), second(59))[0].bleeding, 0);
const mistaken = s => battle.known(number('В'), second(s)).contacts.filter(c => battle.contactView(number('В'), c, second(s)).wrong);
assert.equal(mistaken(22).length, 1);  // по расписанию В до 25-й секунды принимает врага за своего
assert.equal(mistaken(28).length, 0);

// Плавное движение: в середине шага боец посередине, стоящий не сдвигается.
const anchor = number('А');
const [a, middle, b] = [0, 0.5, 1].map(part => battle.pose(anchor, second(5) + part));
assert.ok(Math.hypot(a.x - b.x, a.y - b.y) > 0.05);
assert.ok(Math.abs(middle.x - (a.x + b.x) / 2) < 1e-9 && Math.abs(middle.y - (a.y + b.y) / 2) < 1e-9);

// Перемотка по решениям: вперёд проходит каждое новое решение один раз, назад столько же.
for (const who of [null, number('А')]) {
  const expected = [...new Set(battle.fighters.flatMap((_, i) => (who === null || who === i ? battle.turns(i).map(t => t.tick) : [])))];
  expected.sort((x, y) => x - y);
  const forward = [], back = [];
  for (let t = battle.nextChoice(who, 0, 1); t !== null; t = battle.nextChoice(who, t, 1)) forward.push(t);
  for (let t = battle.nextChoice(who, battle.lastTick + 1, -1); t !== null; t = battle.nextChoice(who, t, -1)) back.unshift(t);
  assert.ok(expected.length > 5);
  assert.deepEqual(forward, expected);
  assert.deepEqual(back, expected);
}

// Отметки и полёты за весь бой достаются по кускам без потерь и повторов.
for (const [list, get] of [[battle.marks, battle.marksBetween], [battle.flights, battle.flightsBetween]]) {
  let count = 0;
  for (let t = -1; t < battle.lastTick; ++t) count += get(t, t + 1).length;
  assert.equal(count, list.length);
  assert.ok(count > 0);
}
assert.equal(battle.marks.filter(m => m.kind === MARK.hit).length, 3);
assert.ok(battle.marks.some(m => m.kind === MARK.nearMiss && m.from));
assert.ok(battle.events(number('В')).some(e => e.text === 'Ранение: голова, АК-74'));

// Важное по времени: контакт и первый выстрел каждой стороны, все раны, все потери. Список по порядку.
const important = battle.highlights();
const count = start => important.filter(h => h.text.startsWith(start)).length;
assert.deepEqual(['Впервые узнал врага', 'Первый выстрел', 'Ранение', 'Попал в своего'].map(count), [2, 2, 3, 0]);
assert.ok(important.every((h, k) => k === 0 || important[k - 1].tick <= h.tick));
const death = important.find(h => h.who === number('Противник 4') && h.text === 'Теперь убит');
assert.ok(death);
assert.equal(battle.recent(death.who, death.tick, 20), death);
assert.notEqual(battle.recent(death.who, death.tick - 1, 20), death);
assert.equal(battle.recent(death.who, death.tick + 20, 20), undefined);
assert.deepEqual(battle.tally(0, 0), {all: 4, active: 4, hurt: 0, down: 0, dead: 0});
assert.deepEqual(battle.tally(0, battle.lastTick), {all: 4, active: 4, hurt: 1, down: 0, dead: 0});
assert.deepEqual(battle.tally(1, battle.lastTick), {all: 4, active: 2, hurt: 0, down: 1, dead: 1});
assert.equal(battle.tally(1, death.tick - 1).dead, 0);

// Раны подряд это одна строка, попадания в убитого не считаются.
{
  const copy = structuredClone(film);
  const hit = (tick, who) => [tick, MARK.hit, 0, who, 0, 0, 0, 1];
  copy.marks = [hit(100, 0), hit(100, 0), hit(140, 0), hit(181, 0), hit(death.tick + 1, death.who)];
  const wounds = openBattle(copy).highlights().filter(h => h.text.startsWith('Ранение'));
  const region = film.words.region[1];
  assert.deepEqual(wounds.map(h => [h.tick, h.start, h.text]),
    [[100, 'Ранение: ' + region, 'Ранение: ' + region + ', всего ран: 3'], [181, 'Ранение: ' + region, 'Ранение: ' + region]]);
}

// Попадание в своего видно отдельно, вместе с тем, что стрелок о нём думал. В себя, во врага и в убитого не считается.
{
  const copy = structuredClone(film);
  const [shooter, friend, enemy] = [number('А'), number('Б'), number('Противник 1')];
  const hit = (tick, cause, target) => [tick, MARK.hit, cause, target, 0, 0, 0, 1];
  copy.marks = [hit(100, shooter, friend), hit(110, shooter, friend), hit(200, shooter, friend), hit(300, shooter, friend), hit(400, shooter, friend),
    hit(500, shooter, enemy), hit(520, shooter, shooter), hit(540, -1, friend), hit(death.tick + 1, enemy, death.who)];
  const idea = side => [[friend, side, 0, 0, 0, 90, 0, -1, -1]];
  copy.fighters[shooter].known = [[150, idea(-1), []], [250, idea(0), []], [350, idea(1), []]];
  const own = openBattle(copy).highlights().filter(h => h.own);
  assert.deepEqual(own.map(h => [h.tick, h.who, h.text]), [
    [100, shooter, 'Попал в своего: Б (не знал, что это он), всего попаданий: 2'], [200, shooter, 'Попал в своего: Б (не понял, чей он)'],
    [300, shooter, 'Попал в своего: Б (знал, что свой)'], [400, shooter, 'Попал в своего: Б (принял за врага)']]);
}

// --- Страница говорит то, что в записи, даже если записано странное ---
const changed = change => {
  const copy = structuredClone(film);
  change(copy);
  return openBattle(copy);
};
const flint = number('Б');

// Ошибочные числа видны и не похожи друг на друга.
assert.deepEqual([NaN, Infinity, -Infinity, -0.5].map(scoreText), ['оценка не число', 'оценка +бесконечность', 'оценка −бесконечность', 'оценка −0,50']);
assert.equal(percentText(NaN), 'не число');
assert.equal(signedText(0.25), '+0,25');
const odd = changed(f => {
  f.fighters[flint].choices[0][1][5] = 2e15;
  f.fighters[flint].choices[0][2][0][5] = -3e15;
  f.fighters[flint].state[2] = 2e15;       // страх в первой строке
  f.fighters[flint].state[10 + 2] -= 2e15;  // во второй снова обычный
});
assert.ok(Number.isNaN(odd.choice(flint, 0).chosen.score));
assert.equal(odd.choice(flint, 0).rejected[0].score, -Infinity);
assert.ok(Number.isNaN(odd.state(flint, 0).fear));
assert.equal(odd.state(flint, second(75)).fear, battle.state(flint, second(75)).fear);

// Знание: строка с нулём та же, что раньше, незнание отличается от нуля.
const same = [0, 1, 500, 600, 100, 90, 7, -1];
const threat = [0, 90, 10, 80, 50, 4e15, 0, 0b11, 4e15, 4e15];
const learned = changed(f => {
  f.fighters[flint].known = [[5, [same], []], [9, [0, [1, 0, 0, 0, 0, 50, 9, 2]], [threat]], [12, [0, 0], [[0, 90, 10, 80, 50, 25, 0, 0, 300, 400]]]];
});
assert.deepEqual(learned.known(flint, 20).contacts.map(c => [c.subject, c.confidence, c.noticed]), [[0, 90, 7], [1, 50, 9]]);
assert.equal(learned.known(flint, 4).contacts.length, 0);
const [unsure] = learned.known(flint, 10).threats, [sure] = learned.known(flint, 12).threats;
assert.deepEqual([unsure.seconds, unsure.source, unsure.savedBy], [null, null, ['бруствер', 'окоп']]);
assert.deepEqual([sure.seconds, sure.source, sure.savedBy], [2.5, {x: 3, y: 4}, []]);

// Боец ошибся: принял врага за своего, живого за убитого.
const foe = number('Противник 1');
const view = (side, condition, subject = foe) =>
  battle.contactView(flint, {subject, side, x: 0, y: 0, error: 1, confidence: 90, noticed: 0, condition}, 0);
assert.match(view(0, -1).text, /считает своим, а это враг/);
assert.ok(view(0, -1).wrong);
assert.match(view(1, 2).text, /считает врагом\. Думает, что он убит, а он в строю/);
assert.ok(!view(1, 2).wrong);
assert.match(view(-1, -1, -1).text, /неизвестный: не понял, свой или чужой/);

// «Продолжает» только о деле, которое ещё шло.
// Поза врага в памяти и поза цели, когда боец их знает.
assert.match(battle.contactView(flint, {subject: foe, side: 1, x: 0, y: 0, error: 1, confidence: 90, noticed: 0, condition: -1, stance: 2}, 0).text, /запомнил: лежит/);
assert.doesNotMatch(view(1, 2).text, /запомнил/);
assert.match(battle.optionText(flint, 0, {kind: 4, x: 0, y: 0, stance: 0, targetStance: 1}), /, поза цели: пригнулся$/);

// Срыв виден в важном, возвращение в себя нет. Свой, принятый за врага, назван своим.
const broken = changed(f => {
  const s = f.fighters[flint].state;
  f.fighters[flint].state = [...s.slice(0, 10), 20, 0, 0, 2, 0, 0, 0, 0, 0, 0, 20, 0, 0, -2, 0, 0, 0, 0, 0, 0];
  f.fighters.forEach((x, i) => { if (x.side === 0) x.known = []; });
  f.fighters[flint].known = [[7, [[number('А'), 1, 0, 0, 0, 90, 7, -1, -1]], []]];
}).highlights();
assert.deepEqual(broken.filter(h => h.who === flint && h.text.startsWith('Срыв')).map(h => [h.tick, h.who]), [[20, flint]]);
assert.ok(broken.some(h => h.tick === 7 && h.text === 'Впервые узнал врага: А, но это свой'));

const walker = number('Г');
const kept = battle.fighters[walker].choices.map((c, i) => i).filter(i => battle.choice(walker, i).chosen.keep);
const running = i => battle.activity(walker, battle.choice(walker, i).tick - 1).phase === 0;
assert.ok(kept.some(running) && kept.some(i => !running(i)));
for (const i of kept) assert.match(battle.chosenText(walker, i), running(i) ? /^Продолжает начатое/ : /^Ничего нового, ждёт\. Прошлое дело: .+ \(закончил\)$/);

// После гибели заголовок другой, хотя решение то же.
const victim = number('Противник 4');
assert.match(battle.whyTitle(victim, second(73)), /^Почему, решил в 1:1/);
assert.match(battle.whyTitle(victim, second(76)), /^Последнее решение, решил в 1:1/);

// Места словами.
assert.equal(battle.whereText({x: 10, y: 10}, {x: 20, y: 20}), 'в 14 м на северо-восток');
assert.equal(battle.whereText({x: 10, y: 10}, {x: 10, y: 5}), 'в 5,0 м на юг');
assert.match(battle.orderText(flint, 0), /^Занять: место в 24 м на запад, радиус 8,0 м\. Предел риска: обычный риск$/);
assert.match(battle.optionText(number('Г'), second(40), why('Г', 40).rejected[0]), /^Стрелять, в 32 м на запад$/);

// Отделение: кто командует, кому что велено и почему.
const [ours, theirs] = [0, 1];
const split = (squad, s) => battle.groups(squad, second(s)).groups.map(g => [g.word, g.role, battle.names(g.who), g.reason]);
assert.deepEqual(split(ours, 20), [['идти к месту', 'go', 'А, Б, В, Г', null]]);
assert.deepEqual(split(ours, 62), [['идти к месту', 'go', 'А, В', null], ['рывок', 'go', 'Б', 'враг притих, можно сделать рывок'],
  ['прикрывать', 'cover', 'Г', 'прикрыть рывок остальных']]);
assert.match(battle.orderWhy(number('Б'), second(62)), /^Приказал А в 1:01\. Причина: враг притих, можно сделать рывок$/);
assert.equal(battle.orderWhy(number('Б'), 0), 'Дан до боя');
assert.equal(battle.commander(theirs, 0), number('Противник 1'));
// Тяжело раненный и убитый приказа отойти не услышали. Причину командир не назвал.
assert.deepEqual(split(theirs, 84), [['разведать', 'go', 'Противник 1', null], ['отойти', 'go', 'Противник 2', 'не названа']]);
assert.equal(battle.names(battle.groups(theirs, second(84)).out), 'Противник 3, Противник 4');
assert.ok(battle.events(number('Противник 3')).some(e => e.text === 'Не услышал приказ: отойти, не в строю'));
assert.ok(battle.events(number('Б')).some(e => e.text.startsWith('Услышал приказ: рывок. Командир А')));
assert.ok(battle.events(number('А')).some(e => e.text.startsWith('Приказал: рывок. Кому: Б.')));
// Делает ли то, что велено: прикрывает тот, кто стреляет, идёт тот, кто на месте или бежит ближе к месту.
const doing = (squad, s) => battle.groups(squad, second(s)).groups.map(g => [g.word, battle.names(g.done), battle.names(g.not)]);
assert.deepEqual(doing(theirs, 30), [['разведать', '', 'Противник 1'], ['прикрывать', 'Противник 2, Противник 4', ''], ['рывок', 'Противник 3', '']]);
assert.deepEqual(doing(ours, 62)[2], ['прикрывать', '', 'Г']);
assert.ok(battle.obeys(number('А'), second(5)) && !battle.obeys(number('Б'), second(50)));
// На месте приказа стоит, потом уходит с него: уже не выполняет.
{
  const at = f => f.fighters[number('Б')];
  const moving = (place, target, phase) => changed(f => {
    at(f).order = [0, 1, place, 1500, 800, 1, -1, 0];
    at(f).activity = [[0, 1, target, 1500, 0, phase, []]];
  }).obeys(number('Б'), 1);
  const here = 9600;  // там Б стоит в начале боя
  assert.deepEqual([moving(here, 5000, 0), moving(here, 5000, 1)], [false, true]);
  // Бежит к месту и бежит в укрытие, которое к месту лишь чуть ближе.
  assert.deepEqual([moving(5000, 5300, 0), moving(5000, 9000, 0)], [true, false]);
  // Выстрел до приказа прикрывать не в счёт, а новая причина того же приказа прежних выстрелов не отменяет.
  const covering = (shot, from) => changed(f => {
    at(f).order = [0, 1, 0, 0, 0, 1, -1, 0, 50, 2, 0, 0, 0, 0, 1, 2, 30, 0, 0, 0, 0, 0, 0, 2];
    f.marks = [[shot, MARK.shot, number('Б'), -1, 0, 0, 0, 0], [shot, MARK.shot, -1, -1, 0, 0, 0, 0]];
  }).obeys(number('Б'), from);
  assert.deepEqual([covering(40, 60), covering(60, 70), covering(60, 90), covering(60, 161)], [false, true, true, false]);
}
assert.equal(battle.insteadText([number('Б'), number('Г')], second(62)), 'Б «Слежу за полем поверх края»; Г «Сейчас взорвётся, прячусь»');
const orders = list => list.filter(h => /^(Приказал|Теперь командует)/.test(h.text));
// Командир думает раз в секунду: говорит не позже чем через секунду после расписанного времени, слышат через шаг.
const planned = [[24, 'Противник 1', 'Приказал: прикрывать'], [26, 'Противник 1', 'Приказал: рывок'], [28, 'А', 'Приказал: прикрывать'],
  [61, 'А', 'Приказал: рывок'], [82, 'Противник 1', 'Приказал: отойти'], [90, 'А', 'Приказал: идти к месту']];
assert.deepEqual(orders(important).map(h => [battle.fighters[h.who].name, h.start]), planned.map(([, who, text]) => [who, text]));
orders(important).forEach((h, k) => assert.ok(h.tick > second(planned[k][0]) && h.tick <= second(planned[k][0] + 1), h.text + ', шаг ' + h.tick));

// Сменился командир: в строю, но далеко, приказа не услышал. Бой без отделений показывается как раньше.
{
  const row = [second(70), 2, 0, 0, 0, 0, number('В') + 1, 0];  // после приказа, данного до боя: разницы с прошлой строкой
  const taken = changed(f => {
    f.fighters[number('Г')].order = [...f.fighters[number('Г')].order.slice(0, 8), ...row];
    f.marks = [[second(71), MARK.unheard, number('В'), number('Б'), 3, 0, 0, 0]];
  });
  assert.equal(taken.commander(ours, second(69)), number('А'));
  assert.equal(taken.commander(ours, second(72)), number('В'));
  assert.ok(taken.highlights().some(h => h.who === number('В') && h.text === 'Теперь командует отделением'));
  assert.deepEqual(taken.groups(ours, second(72)).deaf, [number('Б')]);
  assert.deepEqual(taken.groups(ours, second(84)).deaf, []);
  const alone = changed(f => { f.squads = []; });
  assert.deepEqual(orders(alone.highlights()), []);
  assert.equal(alone.role(number('Г'), second(62)), null);
}
console.log('страница в порядке');
