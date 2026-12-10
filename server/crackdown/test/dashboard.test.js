import assert from 'node:assert/strict';
import { test } from 'node:test';

import { handleAdmin, resetAdminLimits } from '../src/admin.js';
import { ADMIN_CSS, ADMIN_HTML, ADMIN_JS } from '../src/admin_page.js';
import { metricsDay } from '../src/metrics.js';
import { GAME_ID, PROTOCOL } from '../src/protocol.js';
import { greeted, makeHub } from './harness.js';
import { TOKEN, makeEnv, minidump, submit } from './report_harness.js';

const DAY_MS = 24 * 3600 * 1000;

class Node {
  constructor(tag) {
    this.tag = tag;
    this.children = [];
    this.attrs = {};
    this.listeners = {};
    this.style = {};
    this.className = '';
    this.hidden = false;
    this.value = '';
    this.offsetWidth = 50;
    this.offsetHeight = 20;
    this.ownText = '';
  }

  get firstChild() { return this.children[0] ?? null; }

  get textContent() { return this.ownText + this.children.map((c) => c.textContent).join(''); }

  set textContent(text) {
    this.children = [];
    this.ownText = String(text);
  }

  appendChild(child) {
    this.children.push(child);
    return child;
  }

  removeChild(child) {
    this.children = this.children.filter((c) => c !== child);
    return child;
  }

  setAttribute(name, value) { this.attrs[name] = String(value); }

  getAttribute(name) { return this.attrs[name] ?? null; }

  addEventListener(type, fn) { (this.listeners[type] ??= []).push(fn); }

  fire(type, event = { clientX: 10, clientY: 10 }) { for (const fn of this.listeners[type] ?? []) fn(event); }

  click() { this.clicked = true; }

  getBoundingClientRect() { return { left: 0, top: 0, right: 900, bottom: 200, width: 900, height: 200 }; }

  focus() {}

  scrollIntoView() {}

  contains(node) { return this === node || this.children.some((c) => c.contains(node)); }

  find(predicate, found = []) {
    for (const child of this.children) {
      if (predicate(child)) found.push(child);
      child.find(predicate, found);
    }
    return found;
  }

  hasClass(name) { return (this.attrs.class ?? this.className).split(' ').includes(name); }
}

function cardsOf(html) {
  return [...html.matchAll(/<div class="card"[^>]*data-help="([^"]*)"/g)].map((m) => {
    const card = new Node('div');
    card.setAttribute('data-help', m[1]);
    return card;
  });
}

// The page's fetch goes through the real admin routes, so each tab is checked against the contract the Worker serves.
const adminServices = (env, reports) => ({
  info: { service: 'crackdown', protocol: 1, worker_build: 'test-build' },
  reports,
  lobby: {
    summary: async (days) => env.hub.telemetrySummary(days),
    session: async (diag) => env.hub.telemetrySession(diag),
    metricsSummary: async () => env.hub.metricsSummary(),
    metricsHistory: async (days) => env.hub.metricsHistory(days),
    players: async () => env.hub.adminPlayers(),
    sessions: async () => env.hub.adminSessions(),
    audit: async () => env.hub.adminAudit(),
    endSession: async (diag) => env.hub.adminEndSession(diag),
    setBanned: async (player, banned) => env.hub.adminSetBanned(player, banned),
    health: async () => env.hub.health(),
  },
});

const settle = async () => {
  for (let i = 0; i < 30; i++) await new Promise((resolve) => setImmediate(resolve));
};

async function dashboard(env, days, options = {}) {
  resetAdminLimits();
  const ids = new Map();
  const created = [];
  const copied = [];
  const get = (id) => {
    if (!ids.has(id)) ids.set(id, new Node('div'));
    return ids.get(id);
  };
  const cards = cardsOf(ADMIN_HTML);
  const document = {
    hidden: false,
    activeElement: null,
    getElementById: get,
    createElement: (tag) => {
      const node = new Node(tag);
      created.push(node);
      return node;
    },
    createElementNS: (ns, tag) => new Node(tag),
    createTextNode: (text) => Object.assign(new Node('#text'), { ownText: text }),
    querySelectorAll: () => cards,
    addEventListener() {},
  };
  get('range').value = String(days);
  get('tip').hidden = true;
  const requests = [];
  const posts = [];
  const services = adminServices(env, (options.reports ?? makeEnv()).desk);
  const fetch = async (path, init) => {
    requests.push(path);
    if (init?.method && init.method !== 'GET') posts.push(`${init.method} ${path}`);
    if (options.fetch) {
      const handled = await options.fetch(path, init);
      if (handled !== undefined) return handled;
    }
    const request = new Request(`https://crackdown.saulobenigno.workers.dev${path}`,
      { method: init?.method, headers: init?.headers, body: init?.body });
    return handleAdmin(request, { CRACKDOWN_ADMIN_TOKEN: options.secret ?? TOKEN }, services);
  };
  const storage = { getItem: () => TOKEN, setItem() {}, removeItem() {} };
  const url = { createObjectURL: () => 'blob:test', revokeObjectURL() {} };
  const navigator = { clipboard: { writeText: async (text) => { copied.push(text); } } };
  new Function('document', 'window', 'fetch', 'sessionStorage', 'setInterval', 'clearInterval', 'URL', 'navigator', 'setTimeout', ADMIN_JS)(
    document, { innerWidth: 1200, innerHeight: 800 }, fetch, storage, () => 0, () => {}, url, navigator, (fn) => fn());
  await settle();
  const open = async (view) => {
    get(`tab-${view}`).fire('click');
    await settle();
  };
  const press = async (node) => {
    node.fire('click');
    await settle();
  };
  return { ids, get, cards, tip: get('tip'), requests, posts, created, copied, open, press };
}

const dayAgo = (env, n) => metricsDay(env.clock.now - n * DAY_MS);

function putDay(env, n, columns) {
  const names = Object.keys(columns);
  env.host.sql.run(`INSERT INTO metrics_daily (day, ${names.join(', ')}) VALUES (?, ${names.map(() => '?').join(', ')})`,
    dayAgo(env, n), ...Object.values(columns));
}

function putDimensions(env, n, dimension, values) {
  for (const [value, count] of Object.entries(values)) {
    env.host.sql.run('INSERT INTO metrics_daily_dimensions VALUES (?, ?, ?, ?)', dayAgo(env, n), dimension, value, count);
  }
}

function putPlayers(env, n, keys) {
  for (const key of keys) env.host.sql.run('INSERT INTO metrics_players VALUES (?, ?)', dayAgo(env, n), key);
}

const everyText = (page) => [...page.ids.values()].map((n) => n.textContent).join('\n');
const clean = (text) => !/NaN|Infinity|undefined|\[object/.test(text);
const tipLines = (page) => page.tip.children.map((c) => c.textContent);
const valueLabels = (page, id) => page.get(id).find((n) => n.hasClass('value-label')).map((n) => n.textContent);
const hits = (page, id) => page.get(id).find((n) => n.hasClass('hit'));
const rowsOf = (page, id) => page.get(id).find((n) => n.hasClass('row')).map((r) => ({
  name: r.find((n) => n.hasClass('name'))[0].textContent,
  count: r.find((n) => n.hasClass('count'))[0].textContent,
  width: r.find((n) => n.hasClass('fill'))[0].style.width,
}));
const cardText = (page, id) => page.get(id).find((n) => n.hasClass('card')).map((c) => c.textContent);

test('zero distributions show No data yet: no NaN, Infinity, undefined, percentages or bars', async () => {
  const page = await dashboard(makeHub(), 30);
  for (const id of ['d-occupancy', 'd-lifetime']) {
    const box = page.get(id);
    assert.ok(box.textContent.includes('No data yet'), id);
    assert.ok(!box.textContent.includes('%'), id);
    assert.equal(box.find((n) => n.hasClass('fill')).length, 0, id);
  }
  assert.ok(page.get('activity-note').textContent.startsWith('Session lifecycle statistics begin as sessions end.'));
  assert.ok(clean(everyText(page)));
});

test('a distribution with data shows counts, percentages and no bar for zero values', async () => {
  const env = makeHub();
  putDay(env, 0, { rooms_closed: 20, rooms_with_guest: 15, party_total: 35 });
  putDimensions(env, 0, 'occupancy', { 1: 5, 2: 15 });
  const page = await dashboard(env, 30);
  const rows = rowsOf(page, 'd-occupancy');
  assert.deepEqual(rows.map((r) => r.count), ['5 · 25%', '15 · 75%', '0 · 0%', '0 · 0%']);
  assert.deepEqual(rows.map((r) => Math.round(parseFloat(r.width))), [33, 100, 0, 0]);
  assert.ok(page.get('d-lifetime').textContent.includes('No data yet'));
  assert.ok(page.get('activity-note').textContent.includes('sessions that ended (20)'));
  assert.deepEqual(cardText(page, 'activity'), ['Sessions created0', 'Successful joins0', 'Sessions with a guest15 · 75%',
    'Sessions without a guest5 · 25%', 'Average largest party1.75']);
  assert.ok(clean(everyText(page)));
});

test('the period comparison names both exact ranges and handles an empty previous period', async () => {
  const env = makeHub();
  putDay(env, 0, { sessions: 5, rooms_created: 0, room_joins: 15, rooms_relayed: 2 });
  putDay(env, 40, { sessions: 0, rooms_created: 0, room_joins: 10 });
  putPlayers(env, 1, ['a', 'b', 'c']);
  putPlayers(env, 35, ['a', 'd']);
  const page = await dashboard(env, 30);
  assert.equal(page.get('compare-note').textContent,
    `${dayAgo(env, 29)} to ${dayAgo(env, 0)} compared with ${dayAgo(env, 59)} to ${dayAgo(env, 30)}.`);
  const table = page.get('compare');
  assert.deepEqual(table.find((n) => n.tag === 'th').map((n) => n.textContent), ['Metric', 'This period', 'Previous period', 'Change']);
  const change = (name) => table.find((n) => n.tag === 'tr' && n.children[0]?.textContent === name)[0].children[3].textContent;
  assert.equal(change('Unique players'), '+1 (+50%)');
  assert.equal(change('Sign-ins'), 'new');
  assert.equal(change('Sessions created'), '-');
  assert.equal(change('Successful joins'), '+5 (+50%)');
  assert.deepEqual(table.find((n) => n.tag === 'tr').slice(1).map((r) => r.children[0].textContent), ['Unique players', 'Sign-ins',
    'Sessions created', 'Successful joins', 'Sessions with a guest', 'Peak online', 'Peak in sessions', 'New identities',
    'Sessions advertised', 'Joins without friendship']);
  assert.ok(clean(table.textContent));
});

test('overview cards carry their explanations and show them on hover and keyboard focus', async () => {
  const page = await dashboard(makeHub(), 7);
  const helps = page.cards.map((c) => c.getAttribute('data-help'));
  assert.equal(helps.length, 10);
  assert.equal([...ADMIN_HTML.matchAll(/class="card" tabindex="0" data-help=/g)].length, 10);
  assert.ok(!/\son[a-z]+\s*=/i.test(ADMIN_HTML));
  for (const [i, card] of page.cards.entries()) {
    assert.ok(card.listeners.mousemove && card.listeners.mouseleave && card.listeners.focus && card.listeners.blur);
    card.fire('mousemove');
    assert.equal(page.tip.hidden, false);
    assert.deepEqual(tipLines(page), [helps[i]]);
    card.fire('mouseleave');
    assert.equal(page.tip.hidden, true);
    card.fire('focus', {});
    assert.deepEqual(tipLines(page), [helps[i]]);
    card.fire('blur', {});
    assert.equal(page.tip.hidden, true);
  }
});

test('the tooltips keep online players, unique players, sign-ins, joins and sessions apart', () => {
  const helps = cardsOf(ADMIN_HTML).map((c) => c.getAttribute('data-help'));
  const help = (word) => helps.find((h) => h.startsWith(word));
  assert.match(help('Players connected'), /once per connected account/);
  assert.match(help('Online sign-ins'), /10-minute deduplication window/);
  assert.match(help('Successful session joins'), /not unique players/);
  assert.match(help('A unique player is counted once for today'), /anonymous server-side key/);
  assert.match(help('A unique player is counted once for the whole'), /several days/);
  assert.match(help('Multiplayer sessions currently'), /open/);
});

test('unique player cards show today and the selected period, and the period card follows the range', async () => {
  const env = makeHub();
  putPlayers(env, 0, ['a']);
  putPlayers(env, 3, ['a', 'b']);
  putPlayers(env, 20, ['c']);
  putPlayers(env, 80, ['d']);
  putPlayers(env, 200, ['e']);
  const expected = { 7: '2', 30: '3', 90: '4', 365: '5' };
  for (const [days, count] of Object.entries(expected)) {
    const page = await dashboard(env, Number(days));
    assert.equal(page.get('c-unique-today').textContent, '1');
    assert.equal(page.get('c-unique-range').textContent, count, `${days} days`);
    assert.equal(page.get('c-unique-range-label').textContent, `Unique players · ${days} days`);
  }
});

test('the live cards show their numbers', async () => {
  const env = makeHub();
  greeted(env, 1).call('party.create');
  const page = await dashboard(env, 7);
  assert.equal(page.get('c-online').textContent, '1');
  assert.equal(page.get('c-in-rooms').textContent, '1');
  assert.equal(page.get('c-rooms').textContent, '1');
  assert.equal(page.get('c-peak').textContent, '1');
  assert.equal(page.get('c-sessions').textContent, '1');
  assert.equal(page.get('c-rooms-today').textContent, '1');
  assert.equal(page.get('c-joins-today').textContent, '0');
});

const CHARTS = [['h-unique', 'unique_players', 'Unique players'], ['h-sessions', 'sessions', 'Sign-ins'],
  ['h-rooms', 'rooms_created', 'Sessions created'], ['h-joins', 'room_joins', 'Successful joins'],
  ['h-peak-online', 'peak_online', 'Peak online'], ['h-peak-rooms', 'peak_in_rooms', 'Peak in sessions']];

function seedDaily(env) {
  putDay(env, 0, { sessions: 1175, rooms_created: 805, room_joins: 415, peak_online: 18, peak_in_rooms: 10 });
  putDay(env, 2, { sessions: 3, rooms_created: 2, room_joins: 1, peak_online: 4, peak_in_rooms: 2 });
  putPlayers(env, 0, ['a', 'b']);
  putPlayers(env, 2, ['a']);
}

test('daily bars carry value labels for 7 and 30 days, none for zero bars', async () => {
  for (const days of [7, 30]) {
    const env = makeHub();
    seedDaily(env);
    const page = await dashboard(env, days);
    assert.deepEqual(valueLabels(page, 'h-sessions'), ['3', '1,175'], `${days} days`);
    assert.deepEqual(valueLabels(page, 'h-unique'), ['1', '2'], `${days} days`);
    for (const [id] of CHARTS) assert.equal(hits(page, id).length, days, id);
  }
});

test('daily bars carry no value labels for 90 and 365 days, and keep their tooltips', async () => {
  for (const days of [90, 365]) {
    const env = makeHub();
    seedDaily(env);
    const page = await dashboard(env, days);
    for (const [id] of CHARTS) {
      assert.deepEqual(valueLabels(page, id), [], `${id} ${days}`);
      assert.equal(hits(page, id).length, days, id);
    }
  }
});

test('daily chart tooltips show the metric name and value, never a DOM object', async () => {
  const env = makeHub();
  seedDaily(env);
  const page = await dashboard(env, 30);
  const expected = { 'h-unique': 'Unique players: 2', 'h-sessions': 'Sign-ins: 1,175', 'h-rooms': 'Sessions created: 805',
    'h-joins': 'Successful joins: 415', 'h-peak-online': 'Peak online: 18', 'h-peak-rooms': 'Peak in sessions: 10' };
  for (const [id] of CHARTS) {
    const slots = hits(page, id);
    slots.at(-1).fire('mousemove');
    const [date, metric] = tipLines(page);
    assert.ok(/^\d{1,2} [A-Z][a-z]{2}$/.test(date), date);
    assert.equal(metric, expected[id]);
    slots.at(0).fire('mousemove');
    assert.ok(/^[A-Za-z -]+: 0$/.test(tipLines(page)[1]), tipLines(page)[1]);
    slots.at(0).fire('mouseleave');
    assert.equal(page.tip.hidden, true);
  }
  assert.ok(clean(everyText(page)) && !ADMIN_JS.includes('[object'));
});

test('the daily table carries unique players next to sign-ins, as separate columns', async () => {
  const env = makeHub();
  seedDaily(env);
  const page = await dashboard(env, 7);
  const table = page.get('daily');
  const head = table.find((n) => n.tag === 'th').map((n) => n.textContent);
  assert.deepEqual(head.slice(0, 3), ['Day', 'Sign-ins', 'Unique players']);
  const row = table.find((n) => n.tag === 'tr' && n.children[0]?.textContent === dayAgo(env, 0))[0];
  assert.deepEqual(row.children.slice(1, 3).map((c) => c.textContent), ['1,175', '2']);
});

test('game modes, privacy and builds render from their own daily counts', async () => {
  const env = makeHub();
  putDimensions(env, 0, 'mode', { campaign: 6, keys_to_the_city: 2 });
  putDimensions(env, 0, 'privacy', { public: 3, friends: 5 });
  putDimensions(env, 0, 'guest', { base: 4, tu6: 9 });
  const page = await dashboard(env, 30);
  assert.deepEqual(rowsOf(page, 'd-mode').map((r) => [r.name, r.count]), [['campaign', '6 · 75%'], ['keys_to_the_city', '2 · 25%']]);
  assert.deepEqual(rowsOf(page, 'd-privacy').map((r) => r.name), ['Friends only', 'Public']);
  assert.deepEqual(rowsOf(page, 'd-guest').map((r) => [r.name, r.count]), [['Title Update 6', '9 · 69%'], ['Base game', '4 · 31%']]);
  assert.ok(clean(everyText(page)));
});

test('an empty service shows No data yet for modes, privacy and builds', async () => {
  const page = await dashboard(makeHub(), 7);
  for (const id of ['d-mode', 'd-privacy', 'd-guest']) assert.ok(page.get(id).textContent.includes('No data yet'), id);
});

test('the page never shows the Worker secret warning, keyed or not', async () => {
  for (const env of [makeHub(), makeHub({ metricsSecret: 'k'.repeat(40) })]) {
    const page = await dashboard(env, 7);
    assert.ok(!everyText(page).includes('METRICS_SECRET'));
  }
  assert.ok(!ADMIN_HTML.includes('METRICS_SECRET') && !ADMIN_JS.includes('METRICS_SECRET'));
  assert.ok(!ADMIN_HTML.includes('range-note'));
});

test('moderation shows the abuse counters, and statistics the platform breakdowns', async () => {
  const env = makeHub();
  putDay(env, 0, { rooms_closed: 4, rooms_relayed: 1, incompatible_rejects: 2 });
  putDimensions(env, 0, 'abuse', { hello_reconnect_deduped: 7, party_join_limited: 2 });
  putDimensions(env, 0, 'reject', { online_protocol: 2 });
  putDimensions(env, 0, 'platform', { Windows: 3 });
  putDimensions(env, 0, 'version', { '0.4.2': 3 });
  putDimensions(env, 0, 'country', { BR: 2, Unknown: 1 });
  const page = await dashboard(env, 30);
  await page.open('moderation');
  assert.deepEqual(cardText(page, 'health'), ['Reconnects not counted as sessions7', 'Incompatibility rejects2',
    'Sessions that used the relay1 · 25%', 'Session operations refused2', 'Lobby list requests0', 'Lobby publishes0',
    'Peak players listed in Lobby0', 'Lobby reads refused0', 'New identities0', 'Joins without friendship0']);
  assert.ok(page.get('rejects').textContent.includes('Join refused: different game build'));
  assert.ok(page.get('d-version').textContent.includes('v0.4.2'));
  assert.ok(page.get('d-country').textContent.includes('Unknown'));
  const limits = page.get('limits').textContent;
  for (const word of ['websocket_upgrades', 'report_requests', 'socketsPerIp', 'perAddressPerHour']) assert.ok(limits.includes(word), word);
  assert.ok(clean(everyText(page)));
});

test('opening the dashboard reads the aggregates, the health check and the report list', async () => {
  const page = await dashboard(makeHub(), 365);
  assert.deepEqual([...page.requests].sort(), ['/admin/api/health', '/admin/api/history?days=365', '/admin/api/reports',
    '/admin/api/summary', '/admin/telemetry/summary?days=30']);
  assert.deepEqual(page.posts, []);
});

const connectionReport = { diag: 'abcdef012345',
  ctx: { game: GAME_ID, proto: PROTOCOL, version: '0.4.2', platform: 'Windows', os: '10', arch: 'x64', fp: '9f2c41aa7be0d311', slot: 1,
    host: true, party: 2 },
  session: { dur_ms: 5, ct_usable: true, worker: true, stun: true, direct: true, relay: true, compat: 'ok', reason: 'host_left' },
  peers: [{ ls: 1, rs: 2, state: 'connected', transport: 'relay', direct: 'failed', relay: 'ok', fallback: 'direct_timeout', conn_ms: 1,
    est_ms: 9, ping: { sent: 5, recv: 5, last: 40, min: 30, max: 50, avg: 40, jit: 3, to: 0, ooo: 0, dup: 0, loss: 0 }, tx: 1, rx: 1,
    reconn: 0, reason: '' }] };

test('the overview shows direct versus relay, connection results and service health from recorded data', async () => {
  const env = makeHub();
  const player = greeted(env, 1);
  player.call('telemetry.batch', connectionReport);
  const page = await dashboard(env, 30);
  assert.deepEqual(rowsOf(page, 'd-transport').filter((r) => r.count !== '0 · 0%').map((r) => [r.name, r.count]), [['Relay', '1 · 100%']]);
  assert.deepEqual(cardText(page, 'connections').slice(0, 4), ['Connected pairs1', 'Failed pairs0', 'Success100%', 'Relayed share100%']);
  assert.deepEqual(cardText(page, 'service-health').slice(0, 4),
    ['Online directoryok', 'Bug report storeok', 'Worker buildtest-build', 'Protocol1']);
  assert.ok(!everyText(page).includes(player.who.player));
  assert.ok(clean(everyText(page)));
});

test('an empty overview invents no connection numbers', async () => {
  const page = await dashboard(makeHub(), 30);
  assert.ok(page.get('d-transport').textContent.includes('No data yet'));
  assert.deepEqual(cardText(page, 'connections').slice(2, 4), ['Success–', 'Relayed share–']);
  assert.ok(clean(everyText(page)));
});

test('statistics show weeks, months, relay traffic and average session duration', async () => {
  const env = makeHub();
  putDay(env, 0, { sessions: 4, rooms_created: 2, rooms_closed: 2, lifetime_seconds: 600, relay_frames: 10, relay_bytes: 2048, rooms_relayed: 1 });
  const page = await dashboard(env, 30);
  for (const id of ['weekly', 'monthly']) assert.equal(page.get(id).find((n) => n.tag === 'tr').length, 13, id);
  assert.deepEqual(cardText(page, 'traffic'), ['Average session duration5 min', 'Relayed traffic2.0 KiB', 'Relayed frames10',
    'Sessions that used the relay1 · 50%']);
  assert.ok(clean(everyText(page)));
});

test('the sections sit in their own views, in order', () => {
  const views = ['overview', 'players', 'sessions', 'statistics', 'bugs', 'moderation'];
  const at = views.map((view) => ADMIN_HTML.indexOf(`id="view-${view}"`));
  assert.ok(at.every((i) => i > 0));
  assert.deepEqual([...at].sort((a, b) => a - b), at);
  const sections = Object.fromEntries(views.map((view, i) => [view,
    [...ADMIN_HTML.slice(at[i], at[i + 1] ?? ADMIN_HTML.indexOf('</main>')).matchAll(/<h2 class="section">([^<]*)</g)].map((m) => m[1])]));
  assert.deepEqual(sections, {
    overview: ['Direct versus relay', 'Connection success and failure', 'Service health'],
    players: [],
    sessions: [],
    statistics: ['Period comparison', 'Weekly and monthly activity', 'Multiplayer sessions', 'Game modes and builds',
      'Platforms and countries', 'Relay traffic and service usage', 'Historical activity'],
    bugs: [],
    moderation: ['Abuse protection', 'Rate limits and quotas', 'Administrative audit'],
  });
  const labels = [...ADMIN_HTML.matchAll(/<span (?:id="[^"]*" )?class="label">([^<]*)</g)].map((m) => m[1]);
  assert.deepEqual(labels, ['Online players', 'Players in sessions', 'Active sessions', 'Peak today', 'Peak in period',
    'Unique players today', 'Unique players in period', 'Sign-ins today', 'Sessions today', 'Joins today', 'New', 'Investigating',
    'Awaiting player test', 'Fixed', 'Cannot reproduce', 'Duplicate', 'Closed']);
});

test('the page keeps its controls, themes and wording', () => {
  for (const wanted of ['<option value="7">', '<option value="30" selected>', '<option value="90">', '<option value="365">', 'id="refresh"',
    'id="signout"', 'Admin token', 'Keep for this tab', 'Open dashboard', 'Crackdown Recompiled · Admin']) {
    assert.ok(ADMIN_HTML.includes(wanted), wanted);
  }
  for (const wanted of ['prefers-color-scheme: dark', 'minmax(150px, 1fr)']) assert.ok(ADMIN_CSS.includes(wanted), wanted);
  assert.doesNotMatch(ADMIN_HTML, /Dragon|Alienation|Fighter|Sorceress/);
});

function liveParty(env) {
  const host = greeted(env, 1);
  const guest = greeted(env, 2);
  host.call('friends.add', { code: guest.who.player });
  guest.call('friends.accept', { player: host.who.player });
  host.call('pm.host', { slots: 2, privacy: 'public', mode: 'campaign' });
  const invite = host.call('invite.send', { player: guest.who.player });
  guest.call('invite.accept', { invite: invite.invite });
  return { host, guest };
}

const jsonResponse = (value, status = 200) => ({ ok: status >= 200 && status < 300, status, json: async () => value });
const buttons = (page, id) => page.get(id).find((n) => n.tag === 'button');

test('the Sessions tab lists live and ended sessions without accounts or addresses, and ends one after a second click', async () => {
  const env = makeHub();
  const { host, guest } = liveParty(env);
  const page = await dashboard(env, 7);
  await page.open('sessions');
  assert.equal(page.get('view-sessions').hidden, false);
  assert.equal(page.get('view-overview').hidden, true);
  const live = page.get('sessions').textContent;
  for (const word of ['campaign', 'Public', '2 / 2', 'Base game · 1', 'None']) assert.ok(live.includes(word), word);
  assert.ok(!live.includes(host.who.player) && !live.includes(guest.who.player));
  assert.doesNotMatch(live, /\d+\.\d+\.\d+\.\d+/);
  const [end] = buttons(page, 'sessions');
  await page.press(end);
  assert.deepEqual(page.posts, []);
  assert.equal(end.textContent, 'Confirm end');
  await page.press(end);
  assert.equal(page.posts.length, 1);
  assert.equal(env.hub.stats().parties, 0);
  assert.equal(guest.events('party.ended').at(-1).reason, 'removed');
  assert.equal(page.get('sessions-empty').hidden, false);
  const ended = page.get('ended').textContent;
  for (const word of ['campaign', 'Public', 'removed']) assert.ok(ended.includes(word), word);
  assert.ok(!ended.includes(host.who.player) && !ended.includes(guest.who.player));
});

test('players are blocked from their tab and unblocked from Moderation, with an audit trail', async () => {
  const env = makeHub();
  liveParty(env);
  const page = await dashboard(env, 7);
  await page.open('players');
  const text = page.get('players').textContent;
  for (const word of ['Base game · 1', 'Windows', 'None']) assert.ok(text.includes(word), word);
  const [block] = buttons(page, 'players');
  await page.press(block);
  await page.press(block);
  assert.equal(page.posts.length, 1);
  assert.match(page.posts[0], /^POST \/admin\/api\/players\/[A-Z0-9]{4}-[A-Z0-9]{4}\/ban$/);
  await page.open('moderation');
  assert.equal(buttons(page, 'banned').length, 1);
  assert.ok(page.get('audit').textContent.includes('player_ban'));
  const [unblock] = buttons(page, 'banned');
  await page.press(unblock);
  await page.press(unblock);
  assert.equal(env.host.sql.get('SELECT COUNT(*) AS n FROM bans').n, 0);
  assert.ok(page.get('audit').textContent.includes('player_unban'));
});

test('Moderation blocks a typed Friend Code and refuses anything else', async () => {
  const env = makeHub();
  const player = greeted(env, 1);
  const page = await dashboard(env, 7);
  await page.open('moderation');
  page.get('ban-code').value = 'nonsense';
  await page.press(page.get('ban-button'));
  assert.deepEqual(page.posts, []);
  assert.match(page.get('moderation-note').textContent, /Friend Code/);
  page.get('ban-code').value = player.who.player.toLowerCase();
  await page.press(page.get('ban-button'));
  assert.deepEqual(page.posts, [`POST /admin/api/players/${player.who.player}/ban`]);
  assert.equal(env.host.sql.get('SELECT COUNT(*) AS n FROM bans').n, 1);
});

test('a failed moderation call says so and keeps the dashboard usable', async () => {
  const env = makeHub();
  liveParty(env);
  const page = await dashboard(env, 7, { fetch: async (path) => (path.startsWith('/admin/api/players')
    ? jsonResponse({ error: 'unavailable' }, 502) : undefined) });
  await page.open('players');
  assert.equal(page.get('players-note').textContent, 'The service answered 502.');
});

test('a refused token returns to the sign-in form', async () => {
  const page = await dashboard(makeHub(), 7, { secret: 'another-secret-that-is-long-enough' });
  assert.equal(page.get('dash').hidden, true);
  assert.equal(page.get('login').hidden, false);
  assert.equal(page.get('login-error').textContent, 'The token was not accepted.');
});

test('the Bugs tab lists, opens, answers, downloads and deletes a report', async () => {
  const reports = makeEnv();
  const dump = minidump(96);
  const filed = await submit(reports, { dump_file: 'crackdown_20261127-202020-p7777-face.dmp', dump_bytes: dump.length,
    description: '<img src=x onerror=alert(1)> the game froze on the title screen' });
  const claim = { ticket: filed.body.ticket, receipt: filed.body.receipt };
  await reports.desk.dumpChunk(claim, 0, dump, '203.0.113.9');
  await reports.desk.dumpEnd(claim, '203.0.113.9');
  const { ticket } = filed.body;
  const page = await dashboard(makeHub(), 7, { reports });
  assert.equal(page.get('bug-new-count').textContent, '1');
  await page.open('bugs');
  assert.equal(page.get('c-new').textContent, '1');
  assert.ok(page.get('list').textContent.includes(ticket));
  await page.press(buttons(page, 'list')[0]);
  assert.equal(page.get('title').textContent, ticket);
  assert.ok(page.get('text').textContent.startsWith('<img src=x'));
  assert.ok(page.get('facts').textContent.includes('Attached (96 bytes)'));
  assert.equal(page.get('download-dump').hidden, false);
  assert.ok(page.get('log').textContent.length > 0);

  page.get('report-status').value = 'awaiting_player_test';
  page.get('message').value = 'Please test the new build';
  await page.press(page.get('status-save'));
  assert.equal(page.get('status-note').textContent, 'Saved.');
  assert.equal(reports.service.get(ticket).status, 'awaiting_player_test');
  assert.equal(page.get('c-awaiting_player_test').textContent, '1');

  await page.press(page.get('copy'));
  assert.equal(page.copied.length, 1);
  await page.press(page.get('download'));
  await page.press(page.get('download-dump'));
  const files = page.created.filter((n) => n.tag === 'a').map((n) => n.download);
  assert.equal(files.length, 2);
  assert.match(files[0], /\.log$/);
  assert.match(files[1], /\.dmp$/);

  await page.press(page.get('delete-open'));
  await page.press(page.get('delete-confirm'));
  assert.equal(reports.service.get(ticket), null);
  assert.equal(page.get('empty').hidden, false);
});

test('the dashboard reads only its own routes, with no dangerous construct in production code', () => {
  assert.deepEqual([...new Set([...ADMIN_JS.matchAll(/(?:api|request|downloadNamed)\('(\/[^']*)/g)].map((m) => m[1]))].sort(),
    ['/admin/api/audit', '/admin/api/health', '/admin/api/history?days=', '/admin/api/limits', '/admin/api/players', '/admin/api/players/',
      '/admin/api/reports', '/admin/api/reports/', '/admin/api/sessions', '/admin/api/sessions/', '/admin/api/summary',
      '/admin/telemetry/summary?days=']);
  assert.equal([...ADMIN_JS.matchAll(/fetch\(/g)].length, 1);
  assert.ok(!/innerHTML|outerHTML|insertAdjacentHTML|document\.write|\beval\b|new Function/.test(ADMIN_JS));
  assert.ok(!/localStorage/.test(ADMIN_JS));
});
