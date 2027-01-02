// Рисование и кнопки. Весь счёт в battle.js.
'use strict';
(() => {
  const $ = id => document.getElementById(id);
  const battle = openBattle(JSON.parse($('film').textContent));
  const {film, words, fighters, perSecond} = battle;
  const COLOR = {side: ['#1d5fc4', '#c4261d'], belief: '#7a1fa2', bullet: '#e07b00', guess: '#6b5a3c', role: {cover: '#c77f00', go: '#12b5a6'}, asked: '#e0348b'};
  const mapSize = {x: film.map.width * film.map.cell_mm / 1000, y: film.map.height * film.map.cell_mm / 1000};

  let time = 0;          // в шагах, дробное
  let playing = false;
  let chosen = null;     // номер бойца
  let drawn = true;      // пора перерисовать
  const crowd = fighters.length > 30;
  const live = film.live !== '';  // бой считается прямо сейчас, страница просит продолжение
  let over = !live;
  let only = null;       // сторона, которую оставил отбор, или null
  const view = {x: mapSize.x / 2, y: mapSize.y / 2, scale: 1};  // центр в метрах, точек экрана на метр

  // --- Мелочи для разметки. Текст из записи попадает на страницу только как текст ---
  function make(tag, props = {}, ...children) {
    const {class: name, style, ...rest} = props;
    const node = Object.assign(document.createElement(tag), rest);
    if (name) node.className = name;
    if (style) Object.assign(node.style, style);
    node.append(...children.filter(c => c !== null && c !== undefined));
    return node;
  }
  // JSON превратил бы «не число» и бесконечность в одно и то же.
  const keyOf = v => JSON.stringify(v, (_, x) => (typeof x === 'number' ? String(x) : x));
  const share = v => (Number.isFinite(v) ? v : 0);  // длина полоски, само число рядом словом
  const SIDES = ['Свои', 'Противник'];
  const sideOf = n => fighters[film.squads[n].members[0]].side;
  const squadName = n => SIDES[sideOf(n)] + ', отделение ' + film.squads.slice(0, n + 1).filter((_, k) => sideOf(k) === sideOf(n)).length;
  const capital = s => s.charAt(0).toUpperCase() + s.slice(1);

  // --- Земля: рисуется один раз, точка на клетку ---
  const ground = (() => {
    const {width, height} = film.map;
    const h = battle.heights();
    const canvas = make('canvas', {width, height});
    const g = canvas.getContext('2d');
    const image = g.createImageData(width, height);
    const mix = (a, b, t) => a + (b - a) * Math.min(1, t);
    for (let y = 0; y < height; ++y) {
      for (let x = 0; x < width; ++x) {
        const at = y * width + x;
        const up = h[at] / 100;
        const deep = [66, 50, 30], flat = [219, 207, 162], high = [158, 98, 48];
        const to = up < 0 ? deep : high;
        const share = up < 0 ? Math.sqrt(-up / 2.5) : Math.sqrt(up / 1.5);
        // Свет с северо-запада, чтобы были видны скаты.
        const west = h[at - (x > 0 ? 1 : 0)], north = h[at + (y + 1 < height ? width : 0)];
        const shade = Math.max(-28, Math.min(28, (h[at] * 2 - west - north) * 0.5));
        const out = ((height - 1 - y) * width + x) * 4;
        for (let c = 0; c < 3; ++c) image.data[out + c] = mix(flat[c], to[c], share) + shade;
        image.data[out + 3] = 255;
      }
    }
    g.putImageData(image, 0, 0);
    return canvas;
  })();
  const MATERIAL = ['#8a6a3c', '#6b4a26', '#a5523a', '#8f9296', '#6d7780', '#5f8a45'];
  const FOLIAGE = 5;

  // --- Карта ---
  const map = $('map');
  const g = map.getContext('2d');
  let wide = 0, tall = 0;
  const sx = x => wide / 2 + (x - view.x) * view.scale;
  const sy = y => tall / 2 - (y - view.y) * view.scale;
  const wholeScale = () => Math.min(wide / mapSize.x, tall / mapSize.y) * 0.98;

  function fit() {
    const old = wholeScale();
    const atWhole = !wide || Math.abs(view.scale - old) < 1e-6;
    const ratio = devicePixelRatio || 1;
    const box = $('field').getBoundingClientRect();
    wide = box.width;
    tall = box.height;
    map.width = Math.round(wide * ratio);
    map.height = Math.round(tall * ratio);
    g.setTransform(ratio, 0, 0, ratio, 0, 0);
    if (atWhole) showWhole();
    drawn = true;
  }
  function showWhole() {
    view.x = mapSize.x / 2;
    view.y = mapSize.y / 2;
    view.scale = wholeScale();
    drawn = true;
  }
  function zoom(factor, px = wide / 2, py = tall / 2) {
    const x = view.x + (px - wide / 2) / view.scale, y = view.y - (py - tall / 2) / view.scale;
    view.scale = Math.max(wholeScale() * 0.8, Math.min(120, view.scale * factor));
    view.x = x - (px - wide / 2) / view.scale;
    view.y = y + (py - tall / 2) / view.scale;
    drawn = true;
  }

  function drawGround() {
    g.fillStyle = '#c9ccc0';
    g.fillRect(0, 0, wide, tall);
    g.drawImage(ground, sx(0), sy(mapSize.y), mapSize.x * view.scale, mapSize.y * view.scale);
    for (const [x0, y0, x1, y1, , material] of film.map.obstacles) {
      g.globalAlpha = material === FOLIAGE ? 0.55 : 0.85;
      g.fillStyle = MATERIAL[material];
      g.fillRect(sx(x0 / 100), sy(y1 / 100), (x1 - x0) / 100 * view.scale, (y1 - y0) / 100 * view.scale);
    }
    g.globalAlpha = 1;
    for (const [x0, y0, x1, y1] of film.map.tripwires) line([{ x: x0 / 100, y: y0 / 100 }, { x: x1 / 100, y: y1 / 100 }], '#b3261e', 2);
  }

  function line(points, color, width, dash = []) {
    g.beginPath();
    points.forEach((p, i) => (i ? g.lineTo(sx(p.x), sy(p.y)) : g.moveTo(sx(p.x), sy(p.y))));
    g.strokeStyle = color;
    g.lineWidth = width;
    g.setLineDash(dash);
    g.stroke();
    g.setLineDash([]);
  }
  function ring(x, y, radius, color, width, dash = []) {
    g.beginPath();
    g.arc(sx(x), sy(y), radius, 0, 7);
    g.strokeStyle = color;
    g.lineWidth = width;
    g.setLineDash(dash);
    g.stroke();
    g.setLineDash([]);
  }

  function tag(text, x, y, color) {
    g.font = 'bold 12px system-ui, sans-serif';
    g.textBaseline = 'middle';
    g.lineWidth = 4;
    g.strokeStyle = '#ffffffd0';
    g.strokeText(text, x, y);
    g.fillStyle = color;
    g.fillText(text, x, y);
  }

  // Что в голове у выбранного бойца: приказ, маршрут, цель, отвергнутые места, где он думает, что враг.
  function drawMind(i, tick) {
    const pose = battle.pose(i, time);
    if (pose.condition !== OUT.active) return;
    for (const t of battle.known(i, tick).threats) {
      const spread = Math.max(0.05, t.error);
      g.beginPath();
      g.moveTo(sx(pose.x), sy(pose.y));
      g.arc(sx(pose.x), sy(pose.y), 14 * view.scale, -t.direction - spread, -t.direction + spread);
      g.closePath();
      g.globalAlpha = 0.12 + 0.3 * t.confidence / 100;
      g.fillStyle = COLOR.belief;
      g.fill();
      g.globalAlpha = 1;
      if (t.source) {
        line([{x: t.source.x - 1, y: t.source.y - 1}, {x: t.source.x + 1, y: t.source.y + 1}], COLOR.belief, 3);
        line([{x: t.source.x - 1, y: t.source.y + 1}, {x: t.source.x + 1, y: t.source.y - 1}], COLOR.belief, 3);
      }
    }
    const order = battle.order(i, tick);
    if (order.kind !== 0) {
      ring(order.x, order.y, Math.max(5, order.radius * view.scale), '#2c7d4f', 2, [10, 6]);
    }
    const choice = battle.choice(i, battle.choiceIndex(i, tick));
    (choice ? choice.rejected : []).forEach((o, k) => {
      if (!battle.hasTarget(o.kind)) return;
      ring(o.x, o.y, 8, '#555', 1.5);
      tag(String(k + 1), sx(o.x) - 3, sy(o.y), '#555');
    });
    for (const c of battle.known(i, tick).contacts) {
      const seen = battle.contactView(i, c, tick);
      if (seen.friend && !seen.wrong) continue;  // своих, узнанных верно, не обводим
      g.globalAlpha = 0.35 + 0.65 * share(c.confidence) / 100;
      ring(c.x, c.y, Math.max(13, c.error * view.scale), COLOR.belief, 2, [5, 4]);
      g.globalAlpha = 1;
      if (seen.wrong) tag(seen.friend ? 'думает: свой' : 'думает: враг', sx(c.x) + 16, sy(c.y), COLOR.belief);
    }
    const a = battle.activity(i, tick);
    if (a.phase !== 0) return;
    if (a.kind === 1) {
      const rest = a.route.length ? a.route.slice(nearestLeg(pose, a.route)) : [{x: a.x, y: a.y}];
      line([pose, ...rest], '#fff', 5);
      line([pose, ...rest], COLOR.side[fighters[i].side], 2.5, [8, 5]);
      ring(a.x, a.y, 6, COLOR.side[fighters[i].side], 2.5);
    } else if (battle.hasTarget(a.kind)) {
      line([pose, {x: a.x, y: a.y}], COLOR.side[fighters[i].side] + '90', 1.5, [3, 5]);
    }
  }
  // Толпа на общем виде мельче, чтобы не слипалась.
  const sizeOf = () => Math.max(crowd ? 5 : 8, Math.min(14, view.scale * 0.8));
  // Кому что велено: кольцо у бойца, прерывистое, пока он этого не делает; черта к месту приказа. Черты в большом бою только у отделения выбранного бойца.
  function drawOrders(tick) {
    fighters.forEach((f, i) => {
      const role = battle.role(i, tick);
      if (!role || (only !== null && f.side !== only) || (commanding && f.side !== 0 && i !== chosen)) return;
      const p = battle.pose(i, time), color = COLOR.role[role], r = sizeOf() + (crowd ? 4 : 7);
      if (!crowd || (chosen !== null && fighters[chosen].squad === f.squad)) {
        const o = battle.order(i, tick);
        g.globalAlpha = 0.7;
        line([p, o], color, role === 'go' ? 3 : 2, role === 'go' ? [] : [7, 6]);
        g.globalAlpha = 1;
        if (role === 'go') ring(o.x, o.y, 4, color, 3);
      }
      ring(p.x, p.y, r, '#fff', crowd ? 5 : 7);
      ring(p.x, p.y, r, color, crowd ? 3 : 4, battle.obeys(i, tick) ? [] : crowd ? [3, 3] : [6, 5]);
    });
  }
  // Куда велел игрок: флажок, и черта к нему, пока боец не на месте.
  function drawAsked(tick) {
    for (const i of mine) {
      const ask = sent.get(i) || battle.asked(i, tick), p = battle.pose(i, time);
      if (ask.kind === 0 || p.condition !== OUT.active) continue;
      const o = ask.word === WORD.taken ? battle.order(i, tick) : ask;  // взялся: место уже уточнил командир
      if (o.reason !== undefined && o.reason !== REASON.player) continue;  // сделал, или послали не его
      if (ask.word !== WORD.taken && ask.kind === ORDER.withdraw) continue;  // куда отходить, скажет командир
      if (o.kind !== ORDER.cover && Math.hypot(p.x - o.x, p.y - o.y) <= Math.max(3, o.radius || 0)) continue;
      line([p, o], COLOR.asked, 2, [4, 5]);
      const x = sx(o.x), y = sy(o.y);
      g.beginPath();
      g.moveTo(x, y);
      g.lineTo(x, y - 20);
      g.lineTo(x + 13, y - 15);
      g.lineTo(x, y - 10);
      g.fillStyle = g.strokeStyle = COLOR.asked;
      g.lineWidth = 2;
      g.stroke();
      g.fill();
    }
  }
  function drawCommanders(tick) {
    film.squads.forEach((_, n) => {
      const i = battle.commander(n, tick), p = battle.pose(i, time);
      if (p.condition !== OUT.active || (only !== null && fighters[i].side !== only)) return;
      const size = crowd ? 5 : 8, x = sx(p.x), y = sy(p.y) - (crowd ? 12 : 20);
      g.beginPath();
      for (let k = 0; k < 10; ++k) {
        const far = k % 2 ? size * 0.45 : size, a = -Math.PI / 2 + k * Math.PI / 5;
        g.lineTo(x + far * Math.cos(a), y + far * Math.sin(a));
      }
      g.closePath();
      g.lineWidth = 3;
      g.strokeStyle = '#fff';
      g.stroke();
      g.fillStyle = '#1f2320';
      g.fill();
    });
  }
  // К какой точке маршрута боец сейчас идёт: конец отрезка, к которому он ближе всего.
  function nearestLeg(pose, route) {
    let best = 0, least = Infinity;
    for (let k = 1; k < route.length; ++k) {
      const a = route[k - 1], b = route[k];
      const dx = b.x - a.x, dy = b.y - a.y;
      const t = Math.max(0, Math.min(1, ((pose.x - a.x) * dx + (pose.y - a.y) * dy) / (dx * dx + dy * dy || 1)));
      const far = Math.hypot(a.x + dx * t - pose.x, a.y + dy * t - pose.y);
      if (far < least - 0.01) [best, least] = [k, far];
    }
    return least < 0.5 ? best : 0;
  }

  function drawFlares(tick) {
    for (const m of battle.marks) {
      if (m.kind !== MARK.flare || tick < m.tick || tick - m.tick >= m.detail) continue;
      const glow = g.createRadialGradient(sx(m.x), sy(m.y), 0, sx(m.x), sy(m.y), 45 * view.scale);
      glow.addColorStop(0, '#fff6a8a0');
      glow.addColorStop(1, '#fff6a800');
      g.fillStyle = glow;
      g.fillRect(0, 0, wide, tall);
      ring(m.x, m.y, 7, '#b88a00', 3);
    }
  }

  function drawFire(tick) {
    for (const f of battle.flightsBetween(tick - 2, tick)) {
      const slow = Math.hypot(f.x1 - f.x0, f.y1 - f.y0) < 5;  // мина или граната: точка, а не черта
      if (slow && f.tick !== tick) continue;
      if (!slow) line([{x: f.x0, y: f.y0}, {x: f.x1, y: f.y1}], COLOR.bullet, 1.5);
      else {
        g.beginPath();
        g.arc(sx(f.x1), sy(f.y1), 4, 0, 7);
        g.fillStyle = '#222';
        g.fill();
      }
    }
    for (const m of battle.marksBetween(tick - 2 * perSecond, tick)) {
      const age = (time - m.tick) / perSecond;
      if (m.kind === MARK.shot && age < 0.2) {
        g.beginPath();
        g.arc(sx(m.x), sy(m.y), 6, 0, 7);
        g.fillStyle = '#ffd23c';
        g.fill();
        if (m.cause >= 0) {
          const a = battle.pose(m.cause, m.tick).facing;
          line([m, {x: m.x + 5 * Math.cos(a), y: m.y + 5 * Math.sin(a)}], COLOR.guess, 1.5, [2, 3]);
        }
      } else if ((m.kind === MARK.nearMiss || m.kind === MARK.hit) && m.from && age < 0.25) {
        line([m.from, m], COLOR.guess, 1.5, [2, 3]);
      } else if (m.kind === MARK.explosion) {
        g.globalAlpha = Math.max(0, 1 - age / 1.6);
        g.beginPath();
        g.arc(sx(m.x), sy(m.y), (1 + 4 * Math.min(1, age * 2)) * view.scale, 0, 7);
        g.fillStyle = '#4a3a2a90';
        g.fill();
        g.strokeStyle = '#ff8a1e';
        g.lineWidth = 3;
        g.stroke();
        g.globalAlpha = 1;
      } else if (m.kind === MARK.incoming && age < 1.5) {
        ring(m.x, m.y, 10 + 10 * (1 - age / 1.5), '#a02000', 2, [4, 4]);
      }
      if (m.kind === MARK.hit && age < 1.5) {
        const p = battle.pose(m.target, time);
        ring(p.x, p.y, 14 + 10 * age, '#d4001a', 4);
      }
    }
  }

  function drawFighter(i) {
    const pose = battle.pose(i, time);
    const x = sx(pose.x), y = sy(pose.y);
    const side = fighters[i].side;
    const size = sizeOf();
    g.save();
    g.translate(x, y);
    if (only !== null && side !== only && i !== chosen) g.globalAlpha = 0.25;
    if (team.has(i)) {
      g.beginPath();
      g.arc(0, 0, size + 17, 0, 7);
      g.strokeStyle = COLOR.asked;
      g.lineWidth = 3;
      g.stroke();
    }
    if (i === chosen) {
      g.beginPath();
      g.arc(0, 0, size + (battle.role(i, Math.floor(time)) ? 13 : 7), 0, 7);  // снаружи кольца приказа
      g.strokeStyle = '#ffd400';
      g.lineWidth = 4;
      g.stroke();
    }
    if (pose.condition === OUT.dead) {
      g.beginPath();
      for (const k of [-1, 1]) {
        g.moveTo(-size * 0.7, -size * 0.7 * k);
        g.lineTo(size * 0.7, size * 0.7 * k);
      }
      g.strokeStyle = '#fff';
      g.lineWidth = 6;
      g.stroke();
      g.strokeStyle = '#4a4a4a';
      g.lineWidth = 3;
      g.stroke();
      g.restore();
      return;
    }
    g.rotate(-pose.facing);
    if (pose.condition === OUT.active) {
      g.beginPath();
      g.moveTo(size * 2.1, 0);
      g.lineTo(size * 0.7, -size * 0.7);
      g.lineTo(size * 0.7, size * 0.7);
      g.closePath();
      g.fillStyle = pose.exposed ? '#111' : '#fff';
      g.strokeStyle = COLOR.side[side];
      g.lineWidth = 1.5;
      g.fill();
      g.stroke();
    }
    // Стоит: крупный. Пригнулся: меньше. Лежит: вытянут.
    const long = pose.stance === 2 ? size * 1.35 : pose.stance === 1 ? size * 0.8 : size;
    const across = pose.stance === 2 ? size * 0.62 : long;
    g.beginPath();
    if (side === 0) g.ellipse(0, 0, long, across, 0, 0, 7);
    else {
      g.moveTo(long * 1.25, 0);
      g.lineTo(0, across * 1.25);
      g.lineTo(-long * 1.25, 0);
      g.lineTo(0, -across * 1.25);
      g.closePath();
    }
    g.fillStyle = pose.condition === OUT.active ? COLOR.side[side] : '#777';
    g.strokeStyle = '#fff';
    g.lineWidth = 2;
    g.fill();
    g.stroke();
    g.rotate(pose.facing);
    if (battle.wounds(i, Math.floor(time)).length) {
      g.beginPath();
      const a = size * 0.9, b = -size * 1.1;
      const arm = Math.min(6, size * 0.75), thick = arm / 3;
      g.rect(a - thick, b - arm, 2 * thick, 2 * arm);
      g.rect(a - arm, b - thick, 2 * arm, 2 * thick);
      g.lineWidth = arm / 2;
      g.stroke();
      g.fillStyle = '#d4001a';
      g.fill();
    }
    g.restore();
  }

  // --- Причины над бойцами. Подписи не должны закрывать друг друга и других бойцов ---
  const places = new Map();  // где подпись стояла в прошлый раз, чтобы не прыгала
  function wrap(text, limit) {
    const lines = [''];
    for (const word of text.split(' ')) {
      if (lines[lines.length - 1] && (lines[lines.length - 1] + ' ' + word).length > limit) lines.push(word);
      else lines[lines.length - 1] += (lines[lines.length - 1] ? ' ' : '') + word;
    }
    return lines;
  }
  function drawLabels(tick) {
    const mode = $('labels').value;
    // Углы заняты кнопками и условными знаками.
    const taken = [{x: wide - 190, y: 0, w: 190, h: 46}, {x: 0, y: tall - 46, w: 140, h: 46}];
    if (commanding) taken.push({x: 0, y: 0, w: $('calls').offsetWidth + 16, h: $('calls').offsetHeight + 16});
    const boxes = [];
    const spots = fighters.map((_, i) => {
      const p = battle.pose(i, time);
      return {i, x: sx(p.x), y: sy(p.y), condition: p.condition};
    });
    const hits = (a, b) => a.x < b.x + b.w && b.x < a.x + a.w && a.y < b.y + b.h && b.y < a.y + a.h;
    const free = box => box.x >= 2 && box.y >= 2 && box.x + box.w <= wide - 2 && box.y + box.h <= tall - 2 &&
      !taken.some(t => hits(box, t)) && !spots.some(s => hits(box, {x: s.x - 8, y: s.y - 8, w: 16, h: 16}));
    // «приказ» пишется у своего круга там, где его не закроют ни бойцы, ни подписи. Негде: остаётся в середине.
    const task = chosen === null ? null : battle.order(chosen, tick);
    if (task && task.kind !== 0 && battle.pose(chosen, time).condition === OUT.active) {
      g.font = 'bold 12px system-ui, sans-serif';
      const x = sx(task.x), y = sy(task.y), r = Math.max(5, task.radius * view.scale) + 4;
      const w = g.measureText('приказ').width + 4, h = 16;
      const box = [[x + 7, y - h / 2], [x - w / 2, y - r - h], [x - w / 2, y + r], [x + r, y - h / 2], [x - r - w, y - h / 2]]
        .map(([left, top]) => ({x: left, y: top, w, h})).find(free) || {x: x + 7, y: y - h / 2, w, h};
      taken.push(box);
      tag('приказ', box.x + 2, box.y + h / 2, '#1d6039');
    }
    // «С кем что-то случилось»: пока на виду толпа, подписаны только они. Приблизил, и подписаны все.
    const few = spots.filter(s => s.x >= 0 && s.y >= 0 && s.x <= wide && s.y <= tall).length <= 25;
    const span = 4 * perSecond * Math.max(1, playing ? Number($('speed').value) : 1);
    const lately = s => (mode === 'hot' ? battle.recent(s.i, tick, span) : undefined);
    const shown = s => mode === 'all' || (mode === 'hot' && (few || lately(s))) || (mode === 'ours' && fighters[s.i].side === 0) || s.i === chosen;
    const order = spots.filter(s => mode !== 'hot' || shown(s)).filter(s => only === null || fighters[s.i].side === only || s.i === chosen)
      .filter(s => !commanding || mode !== 'ours' || fighters[s.i].side === 0 || s.i === chosen)
      .sort((a, b) => (b.i === chosen) - (a.i === chosen) || !!lately(b) - !!lately(a) || a.i - b.i);
    for (const s of order) {
      if (s.x < 0 || s.y < 0 || s.x > wide || s.y > tall) continue;
      const f = fighters[s.i];
      const index = battle.choiceIndex(s.i, tick);
      const fresh = lately(s);
      const led = commanding && mine.includes(s.i) && s.condition === OUT.active ? deed(s.i, tick) : null;
      const text = led ? led.does : s.condition !== OUT.active ? words.condition[s.condition] : (fresh ? fresh.start + '. ' : '') + (
        index < 0 ? 'ещё ничего не решал' : battle.choice(s.i, index).chosen.text || 'причина не записана');
      const title = led ? f.name + ': ' + led.told : f.name + (battle.role(s.i, tick) ? ': ' + battle.orderWord(battle.order(s.i, tick)) : '');
      const variants = mode !== 'none' && shown(s) ? [wrap(text, 24), []] : [[]];
      for (const lines of variants) {
        g.font = '12px system-ui, sans-serif';
        let w = Math.max(0, ...lines.map(l => g.measureText(l).width));
        g.font = 'bold 12px system-ui, sans-serif';
        w = Math.max(w, g.measureText(title).width) + 12;
        const h = 18 + 14 * lines.length;
        const around = [];
        for (const gap of [14, 40, 75]) {
          around.push([-w / 2, -h - gap], [-w / 2, gap], [gap, -h / 2], [-w - gap, -h / 2],
            [gap * 0.7, -h - gap * 0.7], [-w - gap * 0.7, -h - gap * 0.7], [gap * 0.7, gap * 0.7], [-w - gap * 0.7, gap * 0.7]);
        }
        const key = s.i + ':' + (lines.length > 0);
        const first = places.get(key);
        const tries = first === undefined ? around.keys() : [first, ...around.keys()];
        let box = null;
        for (const k of tries) {
          const b = {x: s.x + around[k][0], y: s.y + around[k][1], w, h};
          if (!free(b)) continue;
          box = b;
          places.set(key, k);
          break;
        }
        if (!box) continue;
        taken.push(box);
        boxes.push({...box, s, f, title, lines, led});
        break;
      }
    }
    // Сначала все выноски, потом все подписи: линия не должна зачёркивать чужой текст.
    for (const {x, y, w, h, s, f} of boxes) {
      g.beginPath();
      g.moveTo(s.x, s.y);
      g.lineTo(Math.max(x, Math.min(s.x, x + w)), Math.max(y, Math.min(s.y, y + h)));
      g.strokeStyle = COLOR.side[f.side];
      g.lineWidth = 1.5;
      g.stroke();
    }
    g.textBaseline = 'top';
    for (const {x, y, w, h, s, f, title, lines, led} of boxes) {
      g.fillStyle = led && led.state === 'no' ? '#ffdcd6' : s.i === chosen ? '#fff6c9' : '#fffffff0';
      g.beginPath();
      g.roundRect(x, y, w, h, 4);
      g.fill();
      g.fillStyle = COLOR.side[f.side];
      g.fillRect(x, y, 3, h);
      g.fillStyle = led && led.mine ? '#b01e68' : '#1f2320';
      g.font = 'bold 12px system-ui, sans-serif';
      g.fillText(title, x + 7, y + 3);
      g.font = '12px system-ui, sans-serif';
      g.fillStyle = '#1f2320';
      lines.forEach((l, k) => g.fillText(l, x + 7, y + 17 + 14 * k));
    }
  }

  function drawScale() {
    const span = [1, 2, 5, 10, 20, 50, 100].find(m => m * view.scale >= 60) || 200;
    const x = wide - 14 - span * view.scale, y = tall - 14;
    g.strokeStyle = g.fillStyle = '#1f2320';
    g.lineWidth = 2;
    g.beginPath();
    g.moveTo(x, y - 5);
    g.lineTo(x, y);
    g.lineTo(wide - 14, y);
    g.lineTo(wide - 14, y - 5);
    g.stroke();
    g.font = '12px system-ui, sans-serif';
    g.textBaseline = 'bottom';
    g.textAlign = 'right';
    g.fillText(span + ' м, север вверху', wide - 14, y - 6);
    g.textAlign = 'left';
  }

  // --- Правая колонка. Каждый кусок перестраивается, только когда изменился ---
  const pieces = new Map();
  function piece(name, key, build) {
    let p = pieces.get(name);
    if (!p) {
      p = {key: null, node: make('div')};
      pieces.set(name, p);
      $('panel').append(p.node);
    }
    if (p.key === key) return;
    p.key = key;
    p.node.replaceChildren(...build().filter(Boolean));
  }
  function clearPanel() {
    pieces.clear();
    $('panel').replaceChildren();
  }
  function weights(list) {
    const most = Math.max(1, ...list.map(a => Math.abs(share(a.weight))));
    return make('div', {class: 'bars'}, ...[...list].sort((a, b) => Math.abs(share(b.weight)) - Math.abs(share(a.weight))).flatMap(a => [
      make('span', {}, a.name),
      make('i', {}, make('b', {class: a.weight >= 0 ? 'for' : 'against', style: {width: Math.abs(share(a.weight)) / most * 50 + '%'}})),
      make('span', {}, signedText(a.weight)),
    ]));
  }
  function levels(list) {
    return make('div', {class: 'bars level'}, ...list.flatMap(([name, value]) => [
      make('span', {}, name), make('i', {}, make('b', {style: {width: Math.max(0, Math.min(100, share(value))) + '%'}})), make('span', {}, percentText(value)),
    ]));
  }

  function jumpList(items, tick, limit) {
    const now = lastAt(items.length, k => items[k].tick, tick);
    const from = Math.max(0, Math.min(now - Math.floor(limit / 2), items.length - limit));
    return make('ol', {}, ...items.slice(from, from + limit).map((e, k) =>
      make('li', {class: [e.event ? 'event' : '', from + k === now ? 'now' : '', e.tick > tick ? 'later' : ''].join(' ')},
        make('button', {onclick: () => jump(e.tick)}, make('span', {class: 'soft'}, battle.clock(e.tick)), make('span', {}, e.text)))));
  }

  let story = {who: undefined, items: []};
  function storyOf(who) {
    if (story.who === who) return story.items;
    const own = i => [
      ...battle.turns(i).map(t => ({tick: t.tick, text: t.text || 'причина не записана'})),
      ...battle.events(i).map(e => ({...e, event: true})),
    ];
    const items = own(who);
    items.sort((a, b) => a.tick - b.tick);
    story = {who, items};
    return items;
  }

  const DOING = {cover: 'Стреляли за последние 5 с', go: 'На месте или идут туда', null: 'На месте'};
  // Отделение словами: кто командует, кому что велено и почему.
  function squadPiece(n, tick) {
    const leader = battle.commander(n, tick), {groups, out, deaf} = battle.groups(n, tick);
    const down = battle.pose(leader, tick).condition;
    const {task} = film.squads[n];
    piece('squad' + n, keyOf([leader, down, groups, groups.map(x => battle.insteadText(x.not, tick)), out, deaf]), () => [
      make('h3', {class: 'squad ' + (sideOf(n) ? 'theirs' : 'ours')}, squadName(n)),
      make('p', {}, '★ Командир ' + fighters[leader].name + (down === OUT.active ? '' : ', ' + words.condition[down] + ', новых приказов нет') +
        '. Задача: ' + words.order[task[0]]),
      ...groups.flatMap(({word, role, reason, who, done, not}) => [
        make('p', {class: 'group', style: {borderColor: COLOR.role[role] || '#b9beb4'}},
        make('b', {}, capital(word) + ': '), battle.names(who), make('span', {class: 'soft'}, reason === null ? '. Дан до боя' : '. Причина: ' + reason)),
        done.length + not.length ? make('p', {class: 'doing'}, DOING[role] + ': ' + done.length + ' из ' + who.length +
          (not.length ? '. Остальные: ' + battle.insteadText(not, tick) : '')) : null]),
      deaf.length ? make('p', {class: 'soft'}, 'Не услышали нового приказа: ' + battle.names(deaf)) : null,
      out.length ? make('p', {class: 'soft'}, 'Выбыли: ' + battle.names(out)) : null,
    ]);
  }

  function showPanel(tick) {
    if (chosen === null) {
      piece('hello', '', () => [
        make('h2', {style: {borderColor: 'transparent', paddingLeft: 0}}, 'Нажми на бойца'),
        make('p', {}, 'Здесь появится, что он делает и почему, от чего отказался, что знает о враге и как себя чувствует.'),
        make('p', {class: 'soft'}, 'Пробел: пуск и пауза. Стрелки: к прошлому и следующему решению. Колесо приближает карту.'),
      ]);
      if (!crowd) film.squads.forEach((_, n) => squadPiece(n, tick));
      return;
    }
    const items = storyOf(chosen);
    const now = lastAt(items.length, k => items[k].tick, tick);
    const i = chosen, f = fighters[i];
    const pose = battle.pose(i, tick);
    const a = battle.activity(i, tick);
    const index = battle.choiceIndex(i, tick);
    const c = battle.choice(i, index);
    const wounds = battle.wounds(i, tick);
    const ammo = battle.ammo(i, tick);
    const order = battle.orderText(i, tick), given = battle.orderWhy(i, tick);
    const word = f.squad < 0 || pose.condition !== OUT.active ? '' : battle.orderWord(battle.order(i, tick));
    const head = [word, pose.condition, pose.stance, pose.exposed, a.kind, a.phase, a.since, keyOf(ammo), keyOf(wounds)].join();
    piece('head', head, () => [
      make('h2', {class: f.side ? 'theirs' : 'ours'}, f.name),
      word ? make('p', {class: 'group', style: {borderColor: COLOR.role[battle.role(i, tick)] || '#b9beb4'}}, 'Приказ: ', make('b', {}, word)) : null,
      make('p', {}, pose.condition !== OUT.active ? capital(words.condition[pose.condition])
        : capital(words.stance[pose.stance]) + (pose.exposed ? ', высунулся' : '') + '. ' +
          (index < 0 ? 'Ещё ничего не делал' : 'Дело: ' + words.action[a.kind] + ' (' + words.phase[a.phase] + ')')),
      make('p', {class: 'soft'}, (f.weapon < 0 ? 'Без оружия' : words.weapon[f.weapon] + ': ' + ammo.loaded + ', в запасе ' + ammo.spare) +
        '. Гранат ' + ammo.grenades + ', бинтов ' + ammo.bandages),
      ...wounds.map(w => make('p', {style: {color: '#b00014'}}, 'Рана: ' + words.region[w.region] + ', тяжесть ' + percentText(w.severity) + ', ' +
        (w.bleeding === 0 ? 'кровь остановлена' : 'кровь идёт, ' + percentText(w.bleeding)))),
    ]);
    piece('why', (c ? c.tick : -1) + ',' + pose.condition, () => !c ? [make('h3', {}, 'Почему'), make('p', {}, 'Решений ещё не было.')] : [
      make('h3', {}, battle.whyTitle(i, tick)),
      make('p', {class: 'why'}, c.chosen.text || 'Причина не записана'),
      make('p', {class: 'soft'}, battle.chosenText(i, index) + ', ' + scoreText(c.chosen.score)),
      weights(c.chosen.arguments),
      make('h3', {}, 'От чего отказался'),
      ...(c.rejected.length ? c.rejected.map((o, k) => make('div', {class: 'other'},
        make('p', {}, make('b', {}, k + 1 + '. ' + battle.optionText(i, c.tick, o)), ' ', make('span', {class: 'soft'}, scoreText(o.score))),
        make('p', {}, o.text || 'Причина не записана'), weights(o.arguments)))
        : [make('p', {}, 'Других вариантов не записано.')]),
    ]);
    piece('order', order + given, () => [make('h3', {}, 'Приказ'), make('p', {}, order), f.squad < 0 ? null : make('p', {class: 'soft'}, given)]);
    if (f.squad >= 0) squadPiece(f.squad, tick);
    const s = battle.state(i, tick), lived = battle.lived(i, tick), past = battle.past(i, tick);
    piece('state', keyOf([s, lived, past]), () => [
      make('h3', {}, 'Состояние: ' + words.fear[s.fearStage]),
      levels([['подавлен огнём', s.suppression], ['страх', s.fear], ['усталость', s.fatigue], ['стресс', s.stress],
        ['потеря крови', s.bloodLoss], ['верит командиру', s.trust], ['опыт', s.experience]]),
      lived.every(v => Math.abs(v) < 5) ? null : make('p', {}, 'Под впечатлением: ' + words.moment.map((word, k) => [word, lived[k]]).filter(([, v]) => Math.abs(v) >= 5)
        .map(([word, v]) => word + (v < 0 ? ' (испуганный) ' : ' ') + Math.abs(v) + '%').join(', ')),
      past.every(v => v < 1) ? null : make('p', {}, 'Из прошлых боёв: ' + words.moment.map((word, k) => [word, past[k]]).filter(([, v]) => v >= 1).map(([word, v]) => word + ' ' + v + '%').join(', ')),
      s.hoursAwake === 0 ? null : make('p', {class: 'soft'}, 'Без сна, часов: ' + (Number.isFinite(s.hoursAwake) ? s.hoursAwake : 'не число')),
    ]);
    const known = battle.known(i, tick);
    const threats = known.threats.map(t => battle.threatText(i, t, tick));
    // Сначала ошибки, потом враги и неопознанные, свои в конце.
    const people = known.contacts.map(k => battle.contactView(i, k, tick)).sort((x, y) => y.wrong - x.wrong || x.friend - y.friend);
    piece('known', keyOf([threats, people]), () => [
      make('h3', {}, 'Что знает о бое (может ошибаться)'),
      ...threats.map(t => make('p', {}, t)),
      ...people.map(k => make('p', k.wrong ? {style: {color: COLOR.belief, fontWeight: 600}} : {}, k.text)),
      threats.length + people.length ? null : make('p', {}, 'Ничего'),
    ]);
    piece('character', '', () => [
      make('h3', {}, 'Характер'),
      levels(['хладнокровие', 'дисциплина', 'инициатива', 'забота о своих', 'наблюдательность', 'выносливость'].map((n, k) => [n, f.character[k]])),
    ]);
    piece('story', now, () => [make('h3', {}, 'Весь его бой, нажми, чтобы перейти'), jumpList(items, tick, 24)]);
  }

  // --- Список бойцов ---
  const buttons = fighters.map((f, i) => {
    const b = make('button', {class: f.side ? 'theirs' : 'ours', onclick: () => {
      choose(i);
      if (chosen === i) reveal(i);
    }}, make('b', {}, f.name), make('span', {class: 'role'}), make('small', {}));
    return b;
  });
  // Сначала отделения стороны, потом те, кто ни в одном.
  const titles = [0, 1].flatMap(side => [...film.squads.keys(), -1].map(n => {
    const members = (n < 0 ? [...fighters.keys()] : film.squads[n].members).filter(i => fighters[i].side === side && fighters[i].squad === n);
    const head = make('h2', {class: film.squads.length ? 'squad' : ''}, n < 0 ? SIDES[side] : squadName(n));
    if (members.length) $('roster').append(head, ...members.map(i => buttons[i]));
    return {head, members};
  }));
  const nobody = make('p', {class: 'soft', hidden: true}, 'Такого бойца нет.');
  $('roster').append(nobody);
  // Боец за краем карты: сдвинуть карту к нему.
  function reveal(i, scale = view.scale) {
    const p = battle.pose(i, time);
    const x = sx(p.x), y = sy(p.y);
    if (scale === view.scale && x > 30 && y > 30 && x < wide - 30 && y < tall - 30) return;
    view.x = p.x;
    view.y = p.y;
    view.scale = scale;
    drawn = true;
  }
  const fits = i => (only === null || fighters[i].side === only) &&
    fighters[i].name.toLowerCase().includes($('find').value.trim().toLowerCase());
  function filter() {
    only = $('only').value === '' ? null : Number($('only').value);
    buttons.forEach((b, i) => { b.hidden = !fits(i); });
    for (const {head, members} of titles) head.hidden = !members.some(fits);
    nobody.hidden = fighters.some((_, i) => fits(i));
    sortNews();
    drawn = true;
  }

  // --- Важное по времени и счёт ---
  const important = battle.highlights();
  const news = [];
  const sortNews = () => news.forEach((n, k) => { n.hidden = only !== null && important[k].side !== only; });
  const calm = make('li', {class: 'soft'}, live ? 'Пока ни контактов, ни выстрелов, ни потерь.' : 'Ни контактов, ни выстрелов, ни потерь.');
  function addNews() {
    for (const h of important.slice(news.length)) {
      news.push(make('li', {class: (fighters[h.who].side ? 'theirs' : 'ours') + (h.own ? ' own' : '')}, make('button', {onclick: () => {
        play(false);
        jump(h.tick);
        if (chosen !== h.who) choose(h.who);
        reveal(h.who, Math.max(view.scale, wholeScale() * 2.5));
      }}, make('span', {class: 'soft'}, battle.clock(h.tick)), make('span', {}))));
      $('important').append(news[news.length - 1]);
    }
    // Строка об очереди растёт, пока попадания идут подряд. Мига, который страница уже забыла, не показать.
    news.forEach((n, k) => {
      const text = fighters[important[k].who].name + '. ' + important[k].text;
      const button = n.firstChild;
      if (button.lastChild.textContent !== text) button.lastChild.textContent = text;
      if (button.disabled !== important[k].tick < battle.firstTick) {
        button.disabled = !button.disabled;
        button.title = button.disabled ? 'Подробностей этого мига страница уже не хранит' : '';
      }
    });
    sortNews();
    if (news.length) calm.remove();
    else $('important').append(calm);
  }
  addNews();
  let newsAt = null;
  function showImportant(tick) {
    const now = lastAt(important.length, k => important[k].tick, tick);
    if (now === newsAt) return;
    newsAt = now;
    news.forEach((n, k) => {
      n.classList.toggle('now', k === now);
      n.classList.toggle('later', k > now);
    });
    // Не уводить список из-под мыши.
    const list = $('important');
    if (!list.matches(':hover')) list.scrollTop = now < 0 ? 0 : news[now].offsetTop - list.clientHeight / 2;
  }
  let counted = '';
  function showTally(tick) {
    const lines = [0, 1].map(side => {
      const t = battle.tally(side, tick);
      return (side ? 'Противник' : 'Свои') + ': в строю ' + t.active + ' из ' + t.all + (t.hurt ? ', из них ранено ' + t.hurt : '') +
        '. Тяжело ранено ' + t.down + ', убито ' + t.dead;
    });
    if (lines.join() === counted) return;
    counted = lines.join();
    $('tally').replaceChildren(...lines.map((l, side) => make('p', {class: side ? 'theirs' : 'ours'}, l)));
  }
  function showRoster(tick) {
    const leaders = new Set(film.squads.map((_, n) => battle.commander(n, tick)));
    buttons.forEach((b, i) => {
      const {condition} = battle.pose(i, tick);
      const index = battle.choiceIndex(i, tick);
      const text = condition !== OUT.active ? words.condition[condition] : index < 0 ? '' : battle.choice(i, index).chosen.text;
      if (b.lastChild.textContent !== text) b.lastChild.textContent = b.title = text;
      const role = battle.role(i, tick), sign = (leaders.has(i) ? ' ★' : '') + (role ? ' ' + battle.orderWord(battle.order(i, tick)) : '');
      const chip = b.children[1];
      if (chip.textContent !== sign) chip.textContent = sign;
      chip.style.borderColor = COLOR.role[role] || 'transparent';
      b.classList.toggle('out', condition !== OUT.active);
      b.setAttribute('aria-pressed', i === chosen);
    });
  }

  // --- Приказы игрока. Командует он только в живом бою и только когда отделение у него одно ---
  const led = [...film.squads.keys()].filter(n => sideOf(n) === 0);
  const mine = led.length === 1 ? film.squads[led[0]].members : [];
  const commanding = live && mine.length > 0;
  const team = new Set();  // кому достанется следующий приказ
  const sent = new Map();  // ушло программе, но в бою ещё не видно: боец -> приказ и шаг, после которого он появится
  let marking = null;      // рамка, которой обводят бойцов: {x0, y0, x1, y1} в точках экрана
  let hover = null;        // над каким местом карты мышь
  const ORDERS = [[ORDER.take, 'Занять'], [ORDER.hold, 'Держать'], [ORDER.cover, 'Прикрыть огнём'], [ORDER.rescue, 'К раненому'], [ORDER.withdraw, 'Отойти'], [ORDER.none, 'Пусть решает командир']];
  const chips = mine.map((i, k) => make('button', {title: 'Клавиша ' + (k + 1), onclick: () => (commanding ? pick([i], true) : choose(i))}, make('b', {}, fighters[i].name), make('small', {})));
  const groups = [['Все', () => mine], ['Левые', () => wings()[0]], ['Правые', () => wings()[1]]].map(([name, who]) => make('button', {onclick: () => pick(who(), false)}, name));
  const placeless = [ORDER.withdraw, ORDER.none].map(kind => make('button', {onclick: () => command(kind, {x: 0, y: 0})}, ORDERS.find(([k]) => k === kind)[1]));
  $('team').append(...chips);
  $('orders').prepend(...groups, ...placeless);
  for (const id of ['orders', 'calls']) $(id).hidden = !commanding;
  if (commanding) $('labels').value = 'ours';

  const able = i => battle.pose(i, battle.lastTick).condition === OUT.active;
  // add: к уже выбранным, а выбранного убрать. Иначе вместо них.
  function pick(who, add) {
    const list = who.filter(able);
    if (!add) team.clear();
    for (const i of list) add && team.has(i) ? team.delete(i) : team.add(i);
    closeMenu();
    say(team.size ? 'Выбраны: ' + battle.names([...team]) + '. Укажи место' : HELP);
  }
  const HELP = matchMedia('(pointer: coarse)').matches ? 'Выбери бойцов, потом нажми место на карте' : 'Обведи бойцов мышью. Потом правой кнопкой по месту: приказ уйдёт сразу. Левой: выбрать какой';
  function say(text) {
    $('hint').textContent = text;
    drawn = true;
  }
  // Левые и правые: строй делится там, где между соседями больше всего пусто.
  function wings() {
    const row = mine.filter(able).sort((a, b) => battle.pose(a, time).x - battle.pose(b, time).x);
    let cut = 1, widest = -1;
    for (let k = 1; k < row.length; ++k) {
      const gap = battle.pose(row[k], time).x - battle.pose(row[k - 1], time).x;
      if (gap > widest) [cut, widest] = [k, gap];
    }
    return [row.slice(0, cut), row.slice(cut)];
  }
  const placeAt = e => ({x: view.x + (e.offsetX - wide / 2) / view.scale, y: view.y - (e.offsetY - tall / 2) / view.scale});
  const inside = at => at.x >= 0 && at.y >= 0 && at.x < mapSize.x && at.y < mapSize.y;
  const suggested = at => battle.suggest(at, Math.floor(time), 18 / view.scale);
  const closeMenu = () => { $('menu').hidden = true; };
  // Приказы для этого места, подходящий первым и крупным.
  function openMenu(e, beside) {
    const at = placeAt(e);
    if (!inside(at)) return say('Это за краем карты, покажи место на ней');
    const send = kind => () => command(kind, at);
    $('menu').replaceChildren(make('b', {}, battle.names([...team])),
      ...suggested(at).map((kind, k) => make('button', {class: k ? '' : 'main', onclick: send(kind)}, LABEL[kind])),
      beside === null ? '' : make('button', {onclick: () => pick([beside], true)}, 'Взять и бойца: ' + fighters[beside].name),
      make('button', {class: 'soft', onclick: () => pick([], false)}, 'Снять выбор'));
    $('menu').hidden = false;
    $('menu').style.left = Math.max(4, Math.min(e.offsetX + 12, wide - $('menu').offsetWidth - 4)) + 'px';
    $('menu').style.top = Math.max(4, Math.min(e.offsetY - 20, tall - $('menu').offsetHeight - 4)) + 'px';
    $('menu').querySelector('.main').focus({preventScroll: true});
  }
  async function command(kind, at) {
    const who = [...team], body = new URLSearchParams({
      page: film.live, who: who.join(), kind, x: Math.floor(at.x * 100), y: Math.floor(at.y * 100), risk: $('risk').value,
    });
    closeMenu();
    if (!who.length || over) return say(over ? 'Бой окончен' : 'Сначала выбери бойцов');
    team.clear();
    try {
      const answer = await fetch('/order', {method: 'POST', body});
      const said = await answer.text();
      if (!answer.ok) return say('Приказ не ушёл: ' + said);
      for (const i of who) sent.set(i, {tick: JSON.parse(said).tick, kind, ...at, word: WORD.notSaid});
      say('Передано командиру: ' + LABEL[kind].toLowerCase() + '. Кому: ' + battle.names(who));
    } catch {
      say('Приказ не ушёл: программа боя закрыта');
    }
  }
  const LABEL = Object.fromEntries(ORDERS);
  // Что бойцу поручено и что он делает. mine: поручил игрок.
  function deed(i, tick) {
    const ask = battle.asked(i, tick), order = battle.order(i, tick);
    if (sent.has(i)) return {told: LABEL[sent.get(i).kind], does: playing ? 'передаю приказ' : 'услышит после паузы', state: 'wait', mine: true};
    const {state, text} = battle.answer(i, tick), acts = battle.acts(i, tick);
    if (state === null) return {told: battle.orderWord(order), does: acts, state, mine: false};
    return {told: LABEL[ask.kind], does: state === 'yes' ? text + ': ' + acts : text, state, mine: true};
  }
  function showTeam(tick) {
    const shown = commanding || mine.some(battle.everAsked);
    if ($('command').hidden === shown) {
      $('command').hidden = !shown;
      document.querySelector('#legend .asked').hidden = !shown;
    }
    if (!shown) return;
    chips.forEach((chip, k) => {
      const i = mine[k], ask = battle.asked(i, tick);
      if (commanding && !able(i)) team.delete(i);
      if (sent.has(i) && tick > sent.get(i).tick) sent.delete(i);
      const {state, text} = sent.has(i) ? {state: 'wait', text: playing ? 'передаю приказ' : 'передам, когда снимешь с паузы'} : battle.answer(i, tick);
      const line = (ask.kind !== 0 && !sent.has(i) && battle.pose(i, tick).condition === OUT.active ? LABEL[ask.kind] + ': ' : '') + text;
      if (chip.lastChild.textContent !== line) chip.lastChild.textContent = chip.title = line;
      chip.className = state || '';
      chip.setAttribute('aria-pressed', commanding ? team.has(i) : i === chosen);
    });
    for (const button of placeless) button.disabled = over || team.size === 0;
  }
  say(HELP);

  // --- Вести: на что командиру пора посмотреть. Нажал, и карта показывает место ---
  const calls = [];         // что уже показано: вести боя и отказы
  let heard = 0;            // сколько вестей боя разобрано
  let stoppedAt = -Infinity;
  const refusals = new Set();
  const calmTicks = 20 * perSecond;  // чаще этого бой сам не останавливается
  function showCalls(tick) {
    if (!commanding) return;
    const all = battle.calls(), fresh = [];
    while (heard < all.length && all[heard].tick <= tick) fresh.push(all[heard++]);
    for (const i of battle.refusing(mine, tick)) {
      const key = i + ':' + battle.asked(i, tick).since;
      if (refusals.has(key)) continue;
      refusals.add(key);
      fresh.push({tick, who: i, ...battle.place(i, tick), text: fighters[i].name + ' не выполняет приказ: ' + battle.answer(i, tick).text});
    }
    if (!fresh.length) return;
    calls.push(...fresh);
    $('calls').querySelector('ol').replaceChildren(...calls.slice(-3).reverse().map(c => make('li', {}, make('button', {onclick: () => goTo(c)}, make('span', {class: 'soft'}, battle.clock(c.tick)), ' ', c.text))));
    if (!playing || !$('stop').checked || tick - stoppedAt < calmTicks) return;
    stoppedAt = tick;
    play(false);
    say('Пауза: ' + fresh[fresh.length - 1].text + '. Раздай приказы и нажми «Пуск» или пробел');
  }
  function goTo(call) {
    pulse = {x: call.x, y: call.y, until: performance.now() + 3000};
    view.x = call.x;
    view.y = call.y;
    view.scale = Math.max(view.scale, wholeScale() * 2);
    drawn = true;
  }
  let pulse = null;  // место вести, обведено, пока игрок его ищет
  function drawPointing(now) {
    if (pulse) {
      ring(pulse.x, pulse.y, 18 + 14 * ((now / 600) % 1), '#d4001a', 4);
      if (now > pulse.until) pulse = null;
      drawn = true;
    }
    if (marking) {
      g.fillStyle = COLOR.asked + '22';
      g.strokeStyle = COLOR.asked;
      g.lineWidth = 2;
      const {x0, y0, x1, y1} = marking;
      g.fillRect(x0, y0, x1 - x0, y1 - y0);
      g.strokeRect(x0, y0, x1 - x0, y1 - y0);
    } else if (hover && team.size && $('menu').hidden && inside(placeAt(hover))) {
      tag('правой: ' + LABEL[suggested(placeAt(hover))[0]].toLowerCase(), Math.min(hover.offsetX + 16, wide - 150), hover.offsetY + 18, COLOR.asked);
    }
  }

  // --- Полоса времени: сверху взрывы и ранения, снизу решения ---
  const strip = $('strip');
  function drawStrip() {
    const ratio = devicePixelRatio || 1;
    const w = strip.clientWidth, c = strip.getContext('2d');
    strip.width = Math.round(w * ratio);
    strip.height = Math.round(26 * ratio);
    c.setTransform(ratio, 0, 0, ratio, 0, 0);
    const at = tick => 8 + (w - 16) * (tick - battle.firstTick) / Math.max(1, battle.lastTick - battle.firstTick);
    for (const m of battle.marks) {
      if (m.kind !== MARK.explosion && m.kind !== MARK.hit) continue;
      c.fillStyle = m.kind === MARK.hit ? '#d4001a' : '#a79f90';
      c.fillRect(at(m.tick) - 1, m.kind === MARK.hit ? 0 : 4, m.kind === MARK.hit ? 3 : 2, m.kind === MARK.hit ? 13 : 9);
    }
    // Решения двухсот бойцов слились бы в сплошную полосу, вместо них видно, когда чья сторона теряла людей.
    const losses = crowd && chosen === null;
    for (const h of losses ? important : []) {
      if (!h.text.startsWith('Теперь') || h.tick < battle.firstTick) continue;
      c.fillStyle = COLOR.side[h.side];
      c.fillRect(at(h.tick) - 1, h.side ? 21 : 15, 2, 5);
    }
    fighters.forEach((f, i) => {
      if (losses || (chosen !== null && chosen !== i)) return;
      c.fillStyle = COLOR.side[f.side];
      c.globalAlpha = chosen === null ? 0.35 : 1;
      for (const t of battle.turns(i)) if (t.tick >= battle.firstTick) c.fillRect(at(t.tick) - 1, 16, 2, 10);
    });
    c.globalAlpha = 1;
    $('whose').textContent = 'Полоса: красное ранения, серое взрывы, снизу ' + (losses ? 'выбывшие: синее свои, красное противник' : 'решения' + (chosen === null ? ' всех' : ': ' + fighters[chosen].name));
  }

  // --- Управление ---
  function choose(i) {
    chosen = i === chosen ? null : i;
    clearPanel();
    $('panel').scrollTop = 0;
    drawStrip();
    drawn = true;
  }
  function jump(tick) {
    time = Math.max(battle.firstTick, Math.min(battle.lastTick, tick));
    drawn = true;
  }
  function play(on) {
    if (on && over && time >= battle.lastTick) time = battle.firstTick;
    playing = on;
    $('play').textContent = on ? '❚❚ Пауза' : '▶ Пуск';
    if (on && !team.size) say(HELP);
  }
  function step(way) {
    play(false);
    const tick = battle.nextChoice(chosen, Math.floor(time), way);
    jump(tick === null ? (way > 0 ? battle.lastTick : 0) : tick);
  }
  $('play').onclick = () => play(!playing);
  $('back').onclick = () => step(-1);
  $('forward').onclick = () => step(1);
  $('closer').onclick = () => zoom(1.5);
  $('farther').onclick = () => zoom(1 / 1.5);
  $('whole').onclick = showWhole;
  $('labels').onchange = e => {
    e.target.blur();
    drawn = true;
  };
  $('speed').onchange = e => e.target.blur();
  $('only').onchange = e => {
    e.target.blur();
    filter();
  };
  $('find').oninput = filter;
  const setRange = () => {
    $('seek').min = battle.firstTick;
    $('seek').max = battle.lastTick;
  };
  setRange();
  $('seek').oninput = e => jump(Number(e.target.value));
  strip.onclick = e => jump(Math.round(battle.firstTick + (e.offsetX - 8) / (strip.clientWidth - 16) * (battle.lastTick - battle.firstTick)));
  addEventListener('keydown', e => {
    if (e.ctrlKey || e.metaKey || e.altKey || e.target.tagName === 'SELECT') return;
    if (e.target === $('find')) {  // здесь пишут имя, пробел и стрелки нужны тексту
      const first = fighters.findIndex((_, i) => fits(i));
      if (e.code !== 'Enter' || first < 0) return;
      e.target.blur();
      if (chosen !== first) choose(first);
      reveal(first);
      return;
    }
    if (e.code === 'Space') {
      // Иначе пробел ещё раз нажал бы кнопку, на которую только что нажали мышью. Кнопки нажимает Enter.
      if (e.target !== document.body) e.target.blur();
      play(!playing);
    }
    else if (e.code === 'ArrowLeft') step(-1);
    else if (e.code === 'ArrowRight') step(1);
    else if (e.code === 'Escape' && !$('menu').hidden) closeMenu();
    else if (e.code === 'Escape' && team.size) pick([], false);
    else if (commanding && e.code === 'Digit0') pick(mine, false);
    else if (commanding && /^Digit[1-9]$/.test(e.code) && mine[e.code[5] - 1] !== undefined) pick([mine[e.code[5] - 1]], e.shiftKey);
    else if (e.code === 'Escape' && chosen !== null) choose(chosen);
    else return;
    e.preventDefault();
  });

  const fingers = new Map();
  let moved = 0, rights = false;
  map.onpointerdown = e => {
    map.setPointerCapture(e.pointerId);
    if (!fingers.size) moved = 0;
    fingers.set(e.pointerId, {x: e.offsetX, y: e.offsetY});
    // Мышью левая кнопка обводит бойцов, правая двигает карту. Пальцем карту двигают, бойцов выбирают по одному.
    rights = e.button === 2 || (e.button === 0 && e.ctrlKey);
    if (commanding && e.pointerType === 'mouse' && !rights) marking = {x0: e.offsetX, y0: e.offsetY, x1: e.offsetX, y1: e.offsetY};
  };
  map.oncontextmenu = e => commanding && e.preventDefault();
  map.onpointerleave = () => {
    hover = null;
    drawn = true;
  };
  map.onpointermove = e => {
    const old = fingers.get(e.pointerId);
    hover = commanding && e.pointerType === 'mouse' ? {offsetX: e.offsetX, offsetY: e.offsetY} : null;
    drawn ||= team.size > 0;
    if (!old) return;
    if (moved > 5) closeMenu();
    const other = [...fingers].find(([id]) => id !== e.pointerId);
    if (other) {
      const o = other[1];
      const before = Math.hypot(old.x - o.x, old.y - o.y), after = Math.hypot(e.offsetX - o.x, e.offsetY - o.y);
      if (before > 0 && after > 0) zoom(after / before, (e.offsetX + o.x) / 2, (e.offsetY + o.y) / 2);
      moved = 99;
    } else if (marking) {
      Object.assign(marking, {x1: e.offsetX, y1: e.offsetY});
      moved = Math.max(moved, Math.hypot(marking.x1 - marking.x0, marking.y1 - marking.y0));
    } else {
      view.x -= (e.offsetX - old.x) / view.scale;
      view.y += (e.offsetY - old.y) / view.scale;
      moved += Math.hypot(e.offsetX - old.x, e.offsetY - old.y);
    }
    fingers.set(e.pointerId, {x: e.offsetX, y: e.offsetY});
    drawn = true;
  };
  map.onpointercancel = e => {
    fingers.delete(e.pointerId);
    marking = null;
  };
  function pickInside({x0, y0, x1, y1}, add) {
    const within = (v, a, b) => v >= Math.min(a, b) && v <= Math.max(a, b);
    const who = mine.filter(i => {
      const p = battle.pose(i, time);
      return within(sx(p.x), x0, x1) && within(sy(p.y), y0, y1);
    });
    if (add) pick(who.filter(i => !team.has(i)), true);
    else pick(who, false);
  }
  map.onpointerup = e => {
    fingers.delete(e.pointerId);
    const box = marking;
    marking = null;
    if (moved > 5) return void (box && pickInside(box, e.shiftKey));
    if (rights && commanding) return void (inside(placeAt(e)) ? command(suggested(placeAt(e))[0], placeAt(e)) : say('Это за краем карты, покажи место на ней'));
    let best = null, least = 22;
    fighters.forEach((_, i) => {
      const p = battle.pose(i, time);
      const far = Math.hypot(sx(p.x) - e.offsetX, sy(p.y) - e.offsetY);
      if (far < least) [best, least] = [i, far];
    });
    const own = commanding && mine.includes(best) && able(best), finger = e.pointerType !== 'mouse';
    // Пальцем в бойца попадают, целясь в окоп рядом с ним. Поэтому меню, а взять его самого можно оттуда.
    if (team.size && (finger || !own)) return $('menu').hidden ? openMenu(e, own && !team.has(best) ? best : null) : closeMenu();
    if (own) pick([best], e.shiftKey);
    if (best !== null ? best !== chosen : chosen !== null) choose(best === null ? chosen : best);
  };
  map.addEventListener('wheel', e => {
    e.preventDefault();
    zoom(Math.exp(-e.deltaY * 0.0015), e.offsetX, e.offsetY);
  }, {passive: false});

  // --- Кадр ---
  let before = null, rested = 0;
  function paint(now) {
    // Метка кадра бывает чуть раньше прошлого рисования, назад время не идёт. В скрытой вкладке бой стоит.
    if (playing && before !== null && !document.hidden) {
      time = Math.min(battle.lastTick, time + Math.max(0, Math.min(600, now - before)) / 1000 * perSecond * Number($('speed').value));
      if (over && time >= battle.lastTick) play(false);
      drawn = true;
    }
    before = now;
    if (drawn) {
      drawn = false;
      const tick = Math.floor(time);
      drawGround();
      drawFlares(tick);
      drawOrders(tick);
      drawAsked(tick);
      if (chosen !== null) drawMind(chosen, tick);
      for (const want of [false, true]) {  // упавшие снизу, чтобы не закрывали живых
        fighters.forEach((_, i) => { if ((battle.pose(i, time).condition === OUT.active) === want) drawFighter(i); });
      }
      drawCommanders(tick);
      drawFire(tick);
      drawLabels(tick);
      drawScale();
      drawPointing(now);
      $('seek').value = tick;
      $('clock').textContent = battle.clock(tick) + (over ? ' из ' + battle.clock(battle.lastTick) : ', бой идёт');
      // Текст чаще десяти раз в секунду не прочитать.
      if (!playing || now - rested > 100) {
        rested = now;
        showPanel(tick);
        showRoster(tick);
        showImportant(tick);
        showTally(tick);
        showTeam(tick);
        showCalls(tick);
      }
    }
  }
  function frame(now) {
    requestAnimationFrame(frame);  // раньше рисования: ошибка в одном кадре не должна остановить остальные
    paint(now);
  }

  if (film.note) {
    $('note').textContent = film.note;
    $('note').hidden = false;
  }
  if (film.state !== 'complete') {
    $('broken').textContent = film.state === 'torn' ? 'Запись оборвана: бой показан до места обрыва.' : 'Запись испорчена: показана только целая часть боя.';
    $('broken').hidden = false;
  }
  if (film.file || film.title) document.title = (film.file || film.title) + ', бой сверху';
  $('setting').textContent = (film.file ? 'Запись: ' + film.file + '. ' : film.title ? film.title + '. ' : '') + 'Бойцов ' + fighters.length + ', свет ' + film.light + '%' + (film.haze_m ? ', в дымке видно на ' + film.haze_m + ' м' : '');
  const resize = () => {
    fit();
    drawStrip();
  };
  // Новый размер стирает холст, а приходит он уже после кадра. Рисуем сразу: следующего кадра может не быть.
  new ResizeObserver(() => {
    const box = $('field').getBoundingClientRect();
    if (box.width === wide && box.height === tall) return;
    resize();
    paint(performance.now());
  }).observe($('field'));

  if (!film.squads.length) for (const sign of document.querySelectorAll('.squads')) sign.hidden = true;
  if (crowd) $('labels').value = 'hot';

  // Ссылка вида #t=75&f=Б открывает нужный миг и бойца.
  const wanted = new URLSearchParams(location.hash.slice(1));
  if (wanted.has('t')) jump(Math.round(Number(wanted.get('t')) * perSecond) || 0);
  const who = fighters.findIndex(f => f.name === wanted.get('f'));
  if (who >= 0) choose(who);

  // --- Живой бой ---
  // Программа считает ровно настолько вперёд, насколько просит страница. Поэтому пауза останавливает и сам бой,
  // а страница помнит подробности только последних минут: чем больше бойцов, тем меньше.
  if (live) {
    const keep = Math.max(30, 30000 / fighters.length) * perSecond;
    let asked = 0;
    // Время шага: сейчас это за последние две секунды боя, остальное с его начала.
    const past = [];
    const showTimes = now => {
      const last = past[past.length - 1];
      if (last && !over && now[0] - last[0] < perSecond / 2) return;
      past.push(now);
      while (past.length > 2 && now[0] - past[1][0] >= 2 * perSecond) past.shift();
      const [steps, total, longest, at, late, threads] = now, limit = 1000 / perSecond;
      const ms = us => (us / 1000).toFixed(1).replace('.', ',');
      const mean = past.length > 1 && steps > past[0][0] ? (total - past[0][1]) / (steps - past[0][0]) : total / Math.max(1, steps);
      const times = limit * 1000 / Math.max(1, mean);
      $('calc').textContent = 'Расчёт шага: сейчас ' + ms(mean) + ' мс, в среднем ' + ms(total / Math.max(1, steps)) + ', самый долгий ' + ms(longest) +
        ' (в ' + battle.clock(at) + '). Предел ' + limit + ' мс, дольше него шагов: ' + late + ' из ' + steps + '. ' +
        'Расчёт ' + (times >= 1 ? 'быстрее' : 'медленнее') + ' часов в ' + Math.max(times, 1 / times).toFixed(1).replace('.', ',') + ' раза. Потоков: ' + threads;
      $('calc').hidden = false;
    };
    // С какой скоростью бой идёт на самом деле, вместе с пересылкой и рисованием: за последние три секунды.
    let pace = [];
    const showPace = () => {
      const now = performance.now(), wanted = Number($('speed').value), last = pace[pace.length - 1];
      const broken = last && (last.wanted !== wanted || time < last.time || now - last.now > 1500 || time - last.time > 2 * perSecond * wanted);
      if (!playing || document.hidden || broken) pace = [];
      if (playing && !document.hidden) pace.push({now, time, wanted});
      while (pace.length > 2 && now - pace[1].now >= 3000) pace.shift();
      const seconds = pace.length ? (now - pace[0].now) / 1000 : 0;
      const real = seconds < 2 ? wanted : (time - pace[0].time) / perSecond / seconds;
      $('slow').hidden = real > 0.9 * wanted;
      if (!$('slow').hidden) $('slow').textContent = 'компьютер не успевает: скорость ' + real.toFixed(1).replace('.', ',') + ' вместо ' + String(wanted).replace('.', ',');
    };
    const stop = text => {
      over = true;
      play(false);
      $('broken').textContent = text;
      $('broken').hidden = false;
      drawn = true;
    };
    const ask = async () => {
      const ahead = perSecond * Math.max(1, Number($('speed').value)) * 0.7;
      showPace();
      if (playing && !document.hidden && battle.lastTick - time < ahead) {
        const answer = await fetch('/next?page=' + film.live + '&until=' + Math.ceil(time + ahead * 1.5));
        if (answer.status === 409) return stop('Этот бой здесь больше не идёт: он открыт в другом окне, или начат новый.');
        if (!answer.ok) return stop('Бой остановился из-за ошибки: ' + await answer.text());
        const part = await answer.json();
        battle.append(part);
        // Забывать понемногу дорого, поэтому раз в несколько секунд.
        if (battle.lastTick - battle.firstTick > keep * 1.1) battle.forget(Math.min(Math.floor(time), battle.lastTick - keep));
        story.who = undefined;
        over = part.over === 1;
        showTimes(part.times);
        if (important.length > news.length) {
          addNews();
          newsAt = null;
        }
        if (over || battle.lastTick - asked >= perSecond) {  // полоса и список раз в секунду боя
          asked = battle.lastTick;
          setRange();
          addNews();
          drawStrip();
        }
        drawn = true;
      }
      if (!over) setTimeout(run, 30);
      else showEnd();
    };
    const showEnd = () => {
      if (time < battle.lastTick) return void setTimeout(showEnd, 100);  // сосчитан, но ещё не показан
      const left = [0, 1].map(side => battle.tally(side, battle.lastTick).active);
      $('note').textContent = 'Бой окончен: ' + (left[0] + left[1] === 0 ? 'в строю никого не осталось.' : left[0] === 0 ? 'у своих в строю никого.' : 'у противника в строю никого.');
      $('note').hidden = false;
    };
    const run = () => ask().catch(e => stop(e instanceof TypeError ? 'Программа боя закрыта. Запусти её снова и начни новый бой.' : 'Страница сломалась: ' + e));
    $('again').hidden = false;
    $('again').onclick = () => location.assign('/');
    $('repeat').hidden = !commanding;
    $('repeat').onclick = async () => {
      const answer = await fetch('/repeat', {method: 'POST', body: new URLSearchParams({page: film.live})});
      if (answer.ok) location.assign('/battle');
      else stop('Повторить не вышло: ' + await answer.text());
    };
    if (battle.firstTick > 0) $('important').prepend(make('li', {class: 'soft'}, 'Страница открыта в ' + battle.clock(battle.firstTick) + ', что было раньше, она не знает.'));
    time = battle.lastTick;
    play(true);
    run();
  }

  // Закрытому окну браузер даёт один кадр или ни одного (Safari, например), и страница осталась бы пустой.
  // Поэтому первый же кадр рисует всё целиком, а без кадров страница обновляется раз в полсекунды и при возвращении к окну.
  const back = () => {
    if (document.hidden) return;
    resize();
    paint(performance.now());
  };
  document.addEventListener('visibilitychange', back);
  addEventListener('pageshow', back);
  addEventListener('focus', back);
  setInterval(() => {
    if (before === null) resize();
    if (performance.now() - before > 400) paint(performance.now());
  }, 500);
  requestAnimationFrame(now => {
    resize();
    frame(now);
  });
})();
