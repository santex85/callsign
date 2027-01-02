// Игрок командует в живом бою: приказ доходит до бойцов, чужим и чужому сайту отказано, а тот же бой с теми же приказами повторяется.
// Запуск: node order_test.mjs callsign_live ПАПКА_DATA

import assert from 'node:assert/strict';
import {spawn} from 'node:child_process';
import {request} from 'node:http';
import vm from 'node:vm';

const [program, data] = process.argv.slice(2);
const live = spawn(program, ['--data', data, '--no-browser', '--threads', '2'], {stdio: ['ignore', 'pipe', 'inherit']});

const open = html => {
  const [film, code] = [...html.matchAll(/<script[^>]*>([\s\S]*?)<\/script>/g)].map(m => m[1]);
  const module = {exports: {}};
  vm.runInThisContext('(function (module) {' + code + '\n})')(module);
  return {battle: module.exports.openBattle(JSON.parse(film)), ORDER: module.exports.ORDER};
};

try {
  const address = await new Promise((done, fail) => {
    live.stdout.on('data', text => {
      const found = String(text).match(/http:\/\/[\d.:]+/);
      if (found) done(found[0]);
    });
    live.on('exit', code => fail(new Error('программа закрылась: ' + code)));
  });
  const {port} = new URL(address);
  const ask = (method, path, body = '', headers = {}) => new Promise((done, fail) => {
    const r = request({host: '127.0.0.1', port, method, path, headers: {...(method === 'POST' ? {Origin: address} : {}), ...headers, 'Content-Length': Buffer.byteLength(body)}}, answer => {
      const parts = [];
      answer.on('data', p => parts.push(p));
      answer.on('end', () => done({status: answer.statusCode, location: answer.headers.location, text: Buffer.concat(parts).toString()}));
    });
    r.on('error', fail);
    r.end(body);
  });
  const until = async (battle, tick) => {
    while (battle.lastTick < tick) battle.append(JSON.parse((await ask('GET', '/next?page=' + battle.film.live + '&until=' + tick)).text));
  };
  const order = (battle, rest, headers) => ask('POST', '/order', 'page=' + battle.film.live + '&' + rest, headers);

  assert.equal((await ask('POST', '/order', 'page=1&who=1&kind=6&x=0&y=0&risk=1')).status, 409);  // боя ещё нет
  await ask('POST', '/start', 'place=prototype&ours=8&theirs=12&seed=7');
  const {battle: first, ORDER} = open((await ask('GET', '/battle')).text);
  await until(first, 300);

  // Отказано: чужой сайт, прежняя страница, противник, несуществующий боец, непонятный приказ, место за картой.
  const good = 'who=2,3&kind=1&x=5000&y=3000&risk=1';
  assert.equal((await order(first, good, {Origin: 'http://example.com'})).status, 403);
  assert.equal((await ask('POST', '/order', 'page=другая&' + good)).status, 409);
  for (const bad of ['who=2,9&kind=1&x=5000&y=3000&risk=1', 'who=99&kind=1&x=5000&y=3000&risk=1', 'who=&kind=1&x=5000&y=3000&risk=1', 'who=два&kind=1&x=5000&y=3000&risk=1',
    'who=2&kind=7&x=5000&y=3000&risk=1', 'who=2&kind=4&x=5000&y=3000&risk=1', 'who=2&kind=1&x=5000&y=3000&risk=3', 'who=2&kind=1&x=-5&y=3000&risk=1', 'who=2&kind=1&x=99999999&y=3000&risk=1', 'who=2&kind=1']) {
    assert.equal((await order(first, bad)).status, 400, bad);
  }

  assert.equal((await order(first, good)).status, 200);
  await until(first, 500);
  assert.equal((await order(first, 'who=5&kind=6&x=0&y=0&risk=0')).status, 200);
  await until(first, 600);
  assert.equal((await order(first, 'who=2&kind=0&x=0&y=0&risk=1')).status, 200);
  await until(first, 1200);

  assert.ok(first.fighters.every((_, i) => first.asked(i, 300).kind === ORDER.none));  // отвергнутое в бой не попало
  for (const i of [2, 3]) {
    assert.equal(first.asked(i, 301).kind, ORDER.take);
    assert.match(first.answer(i, 301).text, /командир/);
    assert.ok(Array.from({length: 200}, (_, k) => first.order(i, 300 + k)).some(o => o.kind === ORDER.take && o.from === first.film.squads[first.fighters[i].squad].members[0]), 'приказ дошёл голосом командира');
  }
  assert.equal(first.asked(4, 1200).kind, ORDER.none);
  assert.equal(first.asked(5, 1200).kind, ORDER.withdraw);
  assert.equal(first.asked(2, 1200).kind, ORDER.none);
  assert.notEqual(first.order(2, 1200).reason, first.words.why_order.length - 1);  // снова распоряжается командир
  for (let t = 0; t <= 1200; t += 10) first.fighters.slice(0, 8).forEach((_, i) => assert.doesNotMatch(first.answer(i, t).text, /undefined|NaN/));

  // Одна задача двоим: они не расходятся в разные приказы игрока, а что предложить на месте, страница знает.
  const pair = [2, 3].map(i => first.asked(i, 301));
  assert.deepEqual(pair[0], pair[1]);
  const offer = (x, y) => first.suggest({x, y}, 300, 1)[0];
  const foe = first.fighters.findIndex(f => f.side === 1), own = first.fighters.findIndex(f => f.side === 0);
  const at = i => first.pose(i, 300);
  assert.equal(offer(at(foe).x, at(foe).y), ORDER.cover);
  assert.ok(first.isDug({x: 41, y: 31}, 0));
  assert.equal(offer(41, 31), ORDER.hold);      // окоп
  assert.equal(offer(30, 15), ORDER.take);      // поле за спиной
  assert.ok(!first.suggest({x: at(own).x, y: at(own).y}, 300, 1).includes(ORDER.rescue));  // раненых нет
  assert.ok(!first.isDug({x: -5, y: 1e6}, 1));

  // Вести идут по времени, только о своих, и у каждой есть место на карте.
  const calls = first.calls();
  assert.ok(calls.length > 0 && calls.every((c, k) => (k === 0 || c.tick >= calls[k - 1].tick) && first.fighters[c.who].side === 0 && Number.isFinite(c.x) && Number.isFinite(c.y)));
  assert.deepEqual(first.refusing([2], 1200), []);  // ему уже ничего не велено
  for (let t = 300; t <= 1200; t += 20) {
    for (const i of first.refusing([2, 3, 5], t)) assert.equal(first.answer(i, t).state, 'no');
  }

  // Повтор: тот же бой, приказы приходят сами на тех же шагах.
  assert.equal((await ask('POST', '/repeat', 'page=другая')).status, 409);
  assert.equal((await ask('POST', '/repeat', 'page=' + first.film.live)).location, '/battle');
  const {battle: again} = open((await ask('GET', '/battle')).text);
  await until(again, 1200);
  const tracks = battle => battle.fighters.map(f => ['body', 'ammo', 'state', 'order', 'lived', 'why', 'asked', 'refused'].map(name => [f[name].count, ...Array.from({length: f[name].count}, (_, r) => [f[name].get(r, 0), f[name].get(r, 1), f[name].get(r, 2)])]));
  assert.deepEqual(tracks(again), tracks(first));
  assert.deepEqual(again.marks, first.marks);

  // Вмешался в повтор: остальных прежних приказов уже не будет.
  await ask('POST', '/repeat', 'page=' + again.film.live);
  const {battle: other} = open((await ask('GET', '/battle')).text);
  await until(other, 400);
  assert.equal((await order(other, 'who=6&kind=2&x=5000&y=3000&risk=1')).status, 200);
  await until(other, 700);
  assert.equal(other.asked(3, 700).kind, ORDER.take);
  assert.equal(other.asked(6, 700).kind, ORDER.hold);
  assert.equal(other.asked(5, 700).kind, ORDER.none);

  await until(other, 4800);
  assert.ok(other.calls().some(c => c.kind === 'foe' && /заметил врага/.test(c.text)));
} finally {
  live.removeAllListeners('exit');
  live.kill();
}
