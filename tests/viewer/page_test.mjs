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
const {openBattle, unpack, lastAt, MARK} = module.exports;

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
assert.equal(battle.clock(battle.lastTick), '2:00');
assert.equal(battle.heights().length, 400 * 400);
// Дно окопа у левой ячейки 1,1 м, вершина кучи 1,5 м. Клетка 25 см.
assert.equal(battle.heights()[34 * 4 * 400 + 66 * 4], -110);
assert.equal(battle.heights()[Math.floor(61.4 * 4) * 400 + 44 * 4], 150);

assert.equal(why('Кремень', 62).chosen.text, 'Они на открытом месте, бью наискось');
assert.equal(why('Кремень', 62).rejected[0].text, 'Если отсидеться, они дойдут до окопа');
assert.equal(why('Кремень', 62).chosen.arguments[0].name, 'приказ');
assert.equal(battle.words.action[battle.activity(number('Кремень'), second(62)).kind], 'стрелять');
assert.equal(battle.wounds(number('Малёк'), second(26)).length, 0);
assert.equal(battle.wounds(number('Малёк'), second(28))[0].bleeding, 60);
assert.equal(battle.wounds(number('Малёк'), second(50))[0].bleeding, 0);
assert.ok(battle.known(number('Кремень'), second(62)).contacts.length > 0);

// Плавное движение: в середине шага боец посередине, стоящий не сдвигается.
const anchor = number('Якорь');
const [a, middle, b] = [0, 0.5, 1].map(part => battle.pose(anchor, second(33) + part));
assert.ok(Math.hypot(a.x - b.x, a.y - b.y) > 0.05);
assert.ok(Math.abs(middle.x - (a.x + b.x) / 2) < 1e-9 && Math.abs(middle.y - (a.y + b.y) / 2) < 1e-9);

// Перемотка по решениям: вперёд проходит каждое новое решение один раз, назад столько же.
for (const who of [null, number('Кремень')]) {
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
assert.equal(battle.marks.filter(m => m.kind === MARK.hit).length, 4);
assert.ok(battle.marks.some(m => m.kind === MARK.nearMiss && m.from));
assert.ok(battle.events(number('Малёк')).some(e => e.text === 'Ранение: нога, 82-мм миномёт'));
console.log('страница в порядке');
