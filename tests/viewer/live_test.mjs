// Живой бой от начала до конца: программа считает, страница собирает его из кусков, и должно получиться то же, что в записи.
// Запуск: node live_test.mjs callsign_live callsign_view ПАПКА_DATA

import assert from 'node:assert/strict';
import {execFileSync, spawn} from 'node:child_process';
import {mkdtempSync, readFileSync, rmSync} from 'node:fs';
import {request} from 'node:http';
import {tmpdir} from 'node:os';
import {join} from 'node:path';
import vm from 'node:vm';

const [program, viewer, data] = process.argv.slice(2);
const folder = mkdtempSync(join(tmpdir(), 'callsign_live_'));
const live = spawn(program, ['--data', data, '--keep', folder, '--no-browser', '--threads', '2'], {stdio: ['ignore', 'pipe', 'inherit']});

const scripts = html => [...html.matchAll(/<script[^>]*>([\s\S]*?)<\/script>/g)].map(m => m[1]);
const open = html => {
  const [film, code] = scripts(html);
  const module = {exports: {}};
  vm.runInThisContext('(function (module) {' + code + '\n})')(module);
  return module.exports.openBattle(JSON.parse(film));
};

try {
  const address = await new Promise((done, fail) => {
    let said = '';
    live.stdout.on('data', text => {
      said += text;
      const found = said.match(/http:\/\/[\d.:]+/);
      if (found) done(found[0]);
    });
    live.on('exit', code => fail(new Error('программа закрылась: ' + code)));
  });
  const {port} = new URL(address);
  // fetch не даёт подменить Host, поэтому запросы простые.
  const ask = (method, path, {body = '', headers = {}} = {}) => new Promise((done, fail) => {
    const r = request({host: '127.0.0.1', port, method, path, headers: {...(method === 'POST' ? {Origin: address} : {}), ...headers, 'Content-Length': Buffer.byteLength(body)}}, answer => {
      const parts = [];
      answer.on('data', p => parts.push(p));
      answer.on('end', () => done({status: answer.statusCode, location: answer.headers.location, text: Buffer.concat(parts).toString()}));
    });
    r.on('error', fail);
    r.end(body);
  });
  const start = (body, headers) => ask('POST', '/start', {body, headers});

  // Чужому сайту, открытому в том же браузере, отказано.
  const wish = 'place=prototype&ours=8&theirs=12&seed=7';
  assert.equal((await ask('GET', '/battle')).location, '/');  // боя ещё нет
  assert.equal((await start(wish, {Origin: 'http://example.com'})).status, 403);
  assert.equal((await ask('GET', '/', {headers: {Host: 'example.com'}})).status, 403);
  assert.equal((await ask('GET', '/battle')).location, '/');
  for (const bad of ['place=prototype&ours=9&theirs=12', 'place=prototype&ours=8&theirs=0', 'place=copies&side=501', 'place=copies&side=-1', 'ours=8', 'place=open&side=много']) {
    assert.equal((await start(bad)).status, 400, bad);
  }

  assert.equal((await start(wish)).location, '/battle');
  const first = open((await ask('GET', '/battle')).text);
  // Картинка с чужого сайта: Host верный, Origin нет. Пропуск открытой страницы она отнять не должна.
  for (const site of ['cross-site', 'same-site']) {
    for (const path of ['/battle', '/next?page=' + first.film.live + '&until=5', '/']) {
      assert.equal((await ask('GET', path, {headers: {'Sec-Fetch-Site': site}})).status, 403, site + ' ' + path);
    }
  }
  assert.equal((await ask('GET', '/', {headers: {'Sec-Fetch-Site': 'none'}})).status, 200);
  const until = 900;
  // Куски разной длины, в том числе пустые.
  for (let t = 0, n = 0; first.lastTick < until; t = first.lastTick + [1, 0, 7, 40][n++ % 4]) {
    const answer = await ask('GET', '/next?page=' + first.film.live + '&until=' + Math.min(t, until));
    assert.equal(answer.status, 200);
    const part = JSON.parse(answer.text);
    first.append(part);
    const [steps, total, longest, at, late] = part.times;
    assert.equal(steps, first.lastTick);
    assert.ok(longest <= total && at <= steps && late <= steps && (steps === 0 || longest > 0));
  }

  // Вторая страница открыта посреди боя: прежняя продолжения не получает, эта показывает бой с этого мига.
  const second = open((await ask('GET', '/battle')).text);
  assert.equal(second.firstTick, until);
  assert.equal((await ask('GET', '/next?page=' + first.film.live + '&until=1000')).status, 409);
  const end = 1400;
  while (second.lastTick < end) second.append(JSON.parse((await ask('GET', '/next?page=' + second.film.live + '&until=' + end)).text));

  // Новый бой закрывает запись прежнего.
  assert.equal((await start('place=open&side=3&seed=8')).location, '/battle');
  assert.equal((await ask('GET', '/next?page=' + second.film.live + '&until=1500')).status, 409);
  execFileSync(viewer, [join(folder, 'boj-okopy-8-na-12-7.battle')]);
  const whole = open(readFileSync(join(folder, 'boj-okopy-8-na-12-7.html'), 'utf8'));
  assert.equal(whole.lastTick, end);

  const upTo = (list, tick) => list.filter(e => e.tick <= tick);
  const sameAt = (battle, tick) => {
    whole.fighters.forEach((f, i) => {
      for (const what of ['pose', 'ammo', 'state', 'order', 'wounds', 'known']) {
        assert.deepEqual(battle[what](i, tick), whole[what](i, tick), f.name + ', ' + what + ', шаг ' + tick);
      }
      const activity = {...battle.activity(i, tick)};
      assert.deepEqual(activity, whole.activity(i, tick), f.name + ', дело, шаг ' + tick);
      assert.deepEqual(battle.choice(i, battle.choiceIndex(i, tick)), whole.choice(i, whole.choiceIndex(i, tick)), f.name + ', решение, шаг ' + tick);
    });
  };
  for (let t = 0; t <= until; ++t) sameAt(first, t);
  for (let t = until; t <= end; ++t) sameAt(second, t);
  assert.deepEqual(first.marks, upTo(whole.marks, until));
  assert.deepEqual(first.flights, upTo(whole.flights, until));
  assert.ok(first.marks.length > 20);
  whole.fighters.forEach((_, i) => assert.deepEqual(first.turns(i).map(t => t.tick), upTo(whole.turns(i), until).map(t => t.tick)));
  const lines = (list, from, to) => list.filter(h => h.tick > from && h.tick <= to).map(h => [h.tick, h.who, h.start]).sort();
  assert.deepEqual(lines(first.highlights(), -1, until), lines(whole.highlights(), -1, until));
  assert.ok(first.highlights().length > 3);
  // Первые контакты и выстрелы были раньше, чем открыли вторую страницу. Своими она их не выдаёт.
  assert.ok(!second.highlights().some(h => /^(Впервые|Первый)/.test(h.text)));

  // Последнее решение объяснено и тогда, когда страницу открыли или бой забыли уже после него.
  const explained = (battle, tick) => battle.fighters.forEach((_, i) => {
    const index = battle.choiceIndex(i, tick);
    assert.doesNotMatch(battle.chosenText(i, index) + battle.choice(i, index).rejected.map(o => battle.optionText(i, tick, o)), /не число|undefined/);
  });
  explained(second, until);

  // Забытое не возвращается, остальное не меняется.
  const news = first.highlights().length;
  first.forget(600);
  assert.equal(first.firstTick, 600);
  for (let t = 600; t <= until; t += 7) sameAt(first, t);
  explained(first, 600);
  const [said, full] = [first, whole].map(battle => battle.fighters.map((_, i) => battle.chosenText(i, battle.choiceIndex(i, 600))));
  assert.deepEqual(said, full);
  assert.deepEqual(first.marks, whole.marks.filter(m => m.tick >= 600 && m.tick <= until));
  assert.equal(first.highlights().length, news);
  assert.ok(first.fighters.every(f => f.choices[0][0] <= 600 && !(f.choices[1]?.[0] <= 600) && !(f.body.get(1, 0) < f.choices[0][0])));
} finally {
  live.removeAllListeners('exit');
  live.kill();
  rmSync(folder, {recursive: true});
}
