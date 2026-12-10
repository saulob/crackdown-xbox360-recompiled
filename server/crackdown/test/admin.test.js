import assert from 'node:assert/strict';
import { after, before, test } from 'node:test';
import { runInNewContext } from 'node:vm';

import { adminEnabled, handleAdmin, isAdminPath, resetAdminLimits, summaryDays, tokenMatches } from '../src/admin.js';
import { ADMIN_CSS, ADMIN_HTML, ADMIN_JS } from '../src/admin_page.js';
import { GAME_ID, PROTOCOL } from '../src/protocol.js';
import { startLobbyServer } from '../local/server.js';
import { greeted, identity, makeHub } from './harness.js';

const TOKEN = 'correct-horse-battery-staple';
const ENV = { CRACKDOWN_ADMIN_TOKEN: TOKEN };
const DIAG = 'abcdef012345';
const PAYLOAD = '<img src=x onerror=alert(1)>"</td><script>alert(2)</script>';

const get = (path, headers = {}, method = 'GET') => new Request(`https://lobby.example${path}`, { method, headers });
const bearer = (token) => ({ Authorization: `Bearer ${token}` });
const quiet = () => {};

function populated() {
  const env = makeHub();
  const a = greeted(env, 1);
  a.call('telemetry.batch', {
    diag: DIAG,
    ctx: { game: GAME_ID, proto: PROTOCOL, version: '0.4.2', platform: 'Windows', os: '10', arch: 'x64', fp: '9f2c41aa7be0d311', slot: 1,
      host: true, party: 2 },
    session: { dur_ms: 5, ct_usable: true, worker: true, stun: true, direct: true, relay: true, compat: 'ok', reason: 'host_left' },
    peers: [{ ls: 1, rs: 2, state: 'connected', transport: 'relay', direct: 'failed', relay: 'ok', fallback: 'direct_timeout', conn_ms: 1,
      est_ms: 9, ping: { sent: 5, recv: 5, last: 40, min: 30, max: 50, avg: 40, jit: 3, to: 0, ooo: 0, dup: 0, loss: 0 }, tx: 1, rx: 1,
      reconn: 0, reason: '' }],
    events: [{ e: 'relay_fallback', t: 1, f: { reason: 'direct_timeout' } }],
  });
  return env;
}

const INFO = { service: 'crackdown', protocol: 1, worker_build: 'test' };

const lobbyOf = (env) => ({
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
});

const noReports = {
  list: async () => ({ reports: [], total: 0 }),
  get: async () => null,
  setStatus: async () => null,
  remove: async () => false,
  dumpContent: async () => null,
};

const source = (env) => ({ info: INFO, lobby: lobbyOf(env), reports: noReports });

const ADMIN_ROUTES = [['GET', '/admin/telemetry/summary'], ['GET', `/admin/telemetry/session?diag=${DIAG}`],
  ['GET', '/admin/api/summary'], ['GET', '/admin/api/history?days=7'], ['GET', '/admin/api/players'],
  ['GET', '/admin/api/sessions'], ['GET', '/admin/api/audit'], ['GET', '/admin/api/health'], ['GET', '/admin/api/limits'],
  ['GET', '/admin/api/reports'], ['GET', '/admin/api/reports/CDN-AAAAAA'], ['DELETE', '/admin/api/reports/CDN-AAAAAA'],
  ['GET', '/admin/api/reports/CDN-AAAAAA/log'], ['GET', '/admin/api/reports/CDN-AAAAAA/dump'],
  ['POST', '/admin/api/reports/CDN-AAAAAA/status'], ['POST', `/admin/api/sessions/${DIAG}/end`],
  ['POST', '/admin/api/players/AAAA-AAAA/ban'], ['POST', '/admin/api/players/AAAA-AAAA/unban']];

test('every JSON route answers 503 until an admin token of enough length is set', async () => {
  const env = populated();
  resetAdminLimits();
  for (const config of [{}, { CRACKDOWN_ADMIN_TOKEN: '' }, { CRACKDOWN_ADMIN_TOKEN: 'x'.repeat(23) },
    { CRACKDOWN_ADMIN_TOKEN: undefined }, undefined]) {
    for (const [method, path] of ADMIN_ROUTES) {
      const response = await handleAdmin(get(path, bearer(TOKEN), method), config, source(env), quiet);
      assert.equal(response.status, 503, path);
      assert.deepEqual(await response.json(), { error: 'not_configured' });
    }
  }
  assert.equal(adminEnabled(ENV), true);
  assert.equal(adminEnabled({ CRACKDOWN_ADMIN_TOKEN: 'x'.repeat(23) }), false);
});

test('every JSON route and download needs the exact bearer token', async () => {
  const env = populated();
  const rejected = [{}, { Authorization: TOKEN }, { Authorization: `Basic ${TOKEN}` }, bearer(''), bearer('wrong'),
    bearer(`${TOKEN}x`), bearer(TOKEN.slice(0, -1)), bearer(TOKEN.toUpperCase()), { Authorization: `bearer ${TOKEN}` }];
  const untouched = new Proxy({}, { get: () => () => { throw new Error('read before the token matched'); } });
  const closed = { info: INFO, lobby: untouched, reports: untouched };
  for (const [method, path] of ADMIN_ROUTES) {
    for (const headers of rejected) {
      resetAdminLimits();
      const response = await handleAdmin(get(path, headers, method), ENV, closed, quiet);
      assert.equal(response.status, 401, `${path} ${JSON.stringify(headers)}`);
      assert.equal(response.headers.get('WWW-Authenticate'), 'Bearer');
      assert.deepEqual(await response.json(), { error: 'unauthorized' });
    }
    const foreign = { ...bearer(TOKEN), Origin: 'https://other.example' };
    assert.equal((await handleAdmin(get(path, foreign, method), ENV, closed, quiet)).status, 403, path);
  }
  resetAdminLimits();
  for (const [method, path] of ADMIN_ROUTES.filter(([m]) => m === 'GET')) {
    const response = await handleAdmin(get(path, bearer(TOKEN), method), ENV, source(env), quiet);
    assert.ok(response.status === 200 || response.status === 404, `${path} ${response.status}`);
    assert.match(response.headers.get('Content-Type'), /^application\/json/);
    assert.equal(response.headers.get('Cache-Control'), 'no-store');
  }
  assert.equal(tokenMatches(`Bearer ${TOKEN}`, TOKEN), true);
  assert.equal(tokenMatches(`Bearer ${TOKEN}`, 'short'), false);
});

test('repeated failed sign-ins from one address are refused, even with the right token', async () => {
  const env = populated();
  resetAdminLimits();
  const from = (address, token) => handleAdmin(get('/admin/api/summary', { ...bearer(token), 'CF-Connecting-IP': address }),
    ENV, source(env), quiet, 1000);
  let refused = 0;
  for (let i = 0; i < 40 && !refused; i++) refused = (await from('192.0.2.1', 'wrong')).status === 429 ? i : 0;
  assert.ok(refused > 0);
  const blocked = await from('192.0.2.1', TOKEN);
  assert.equal(blocked.status, 429);
  assert.equal(blocked.headers.get('Retry-After'), '60');
  assert.equal((await from('192.0.2.2', TOKEN)).status, 200);
  resetAdminLimits();
});

test('the health route reports each store on its own', async () => {
  const env = populated();
  const read = async (services) => (await handleAdmin(get('/admin/api/health', bearer(TOKEN)), ENV, services, quiet)).json();
  const healthy = await read(source(env));
  assert.deepEqual([healthy.service, healthy.online, healthy.bug_reports], ['crackdown', 'ok', 'ok']);
  const down = async () => { throw new Error('down'); };
  const broken = await read({ info: INFO, lobby: lobbyOf(env), reports: { ...noReports, list: down } });
  assert.deepEqual([broken.online, broken.bug_reports], ['ok', 'unavailable']);
  const offline = await read({ info: INFO, lobby: { ...lobbyOf(env), health: down }, reports: noReports });
  assert.deepEqual([offline.online, offline.bug_reports], ['unavailable', 'ok']);
});

test('the summary and the session route validate their parameters and report failures', async () => {
  const env = populated();
  const ok = async (path) => handleAdmin(get(path, bearer(TOKEN)), ENV, source(env), quiet);
  const summary = await (await ok('/admin/telemetry/summary')).json();
  assert.equal(summary.days, 7);
  assert.equal(summary.totals.sessions, 1);
  assert.equal((await (await ok('/admin/telemetry/summary?days=30')).json()).days, 30);
  for (const days of ['0', '31', '-1', 'x', '1.5', '007', '']) {
    assert.equal((await ok(`/admin/telemetry/summary?days=${days}`)).status, 400, days);
  }
  assert.equal(summaryDays(new URLSearchParams('days=3')), 3);
  const session = await (await ok(`/admin/telemetry/session?diag=${DIAG}`)).json();
  assert.equal(session.diag, DIAG);
  assert.equal(session.reporters[0].peers[0].transport, 'relay');
  for (const diag of ['', 'xyz', 'ABCDEF012345', `${DIAG}0`, '%27%20OR%201=1']) {
    assert.equal((await ok(`/admin/telemetry/session?diag=${diag}`)).status, 400, diag);
  }
  assert.equal((await ok('/admin/telemetry/session?diag=000000000000')).status, 404);
  for (const path of ['/admin/telemetry', '/admin/telemetry/sql', '/admin/api', '/admin/api/sql', '/admin/api/player',
    '/admin/telemetry/summary/x']) {
    assert.equal((await ok(path)).status, 404, path);
  }
  assert.equal((await handleAdmin(get('/admin/telemetry/summary', bearer(TOKEN), 'POST'), ENV, source(env), quiet)).status, 405);

  const logs = [];
  const down = async () => { throw new Error('store is down'); };
  const broken = { info: INFO, lobby: { summary: down, session: down }, reports: noReports };
  const failed = await handleAdmin(get('/admin/telemetry/summary', bearer(TOKEN)), ENV, broken, (t) => logs.push(t));
  assert.equal(failed.status, 502);
  assert.deepEqual(await failed.json(), { error: 'unavailable' });
  assert.equal(logs.length, 1);
  assert.equal((await handleAdmin(get(`/admin/telemetry/session?diag=${DIAG}`, bearer(TOKEN)), ENV, broken, quiet)).status, 502);
});

test('the summary and the session never carry a friend code, a token, an address or a match id', () => {
  const env = populated();
  const text = JSON.stringify([env.hub.telemetrySummary(7), env.hub.telemetrySession(DIAG)]);
  assert.doesNotMatch(text, /[A-Z0-9]{4}-[A-Z0-9]{4}/);
  assert.doesNotMatch(text, /[0-9a-f]{32,}/);
  assert.doesNotMatch(text, /\d+\.\d+\.\d+\.\d+/);
  assert.ok(!text.includes(identity(1).player));
});

test('the dashboard is three same-origin assets under a strict policy, public but empty of data', async () => {
  const env = populated();
  const asset = async (path, config = ENV) => handleAdmin(get(path), config, source(env), quiet);
  for (const [path, type, body] of [['/admin', 'text/html', ADMIN_HTML], ['/admin/', 'text/html', ADMIN_HTML],
    ['/admin/app.css', 'text/css', ADMIN_CSS], ['/admin/app.js', 'text/javascript', ADMIN_JS]]) {
    for (const config of [ENV, {}]) {
      const response = await asset(path, config);
      assert.equal(response.status, 200, path);
      assert.ok(response.headers.get('Content-Type').startsWith(type), path);
      assert.equal(response.headers.get('Cache-Control'), 'no-store');
      assert.equal(response.headers.get('X-Frame-Options'), 'DENY');
      const policy = response.headers.get('Content-Security-Policy');
      assert.match(policy, /default-src 'none'; script-src 'self'; style-src 'self'; connect-src 'self'/);
      assert.doesNotMatch(policy, /unsafe-|https?:/);
      assert.equal(await response.text(), body, path);
    }
  }
  assert.equal((await asset('/admin/app.map')).status, 404);
  assert.equal((await handleAdmin(get('/admin', {}, 'POST'), ENV, source(env), quiet)).status, 405);
  assert.doesNotMatch(ADMIN_HTML, /<style|<script(?![^>]*src="\/admin\/app\.js")|<img\b|<iframe|<form[^>]*action|\son[a-z]+\s*=/i);
  for (const page of [ADMIN_HTML, ADMIN_CSS, ADMIN_JS]) {
    assert.doesNotMatch(page.replaceAll('http://www.w3.org/2000/svg', ''), /https?:\/\/|\/\/cdn|@import|url\(/i);
    assert.ok(!page.includes(TOKEN));
  }
  assert.doesNotMatch(ADMIN_JS, /innerHTML|outerHTML|insertAdjacentHTML|document\.write|\beval\b|new Function|setAttribute\(\s*['"]style/);
  assert.doesNotMatch(ADMIN_JS, /localStorage|console\.log/);
  assert.equal(isAdminPath('/admin'), true);
  assert.equal(isAdminPath('/administrator'), false);
});

class FakeNode {
  constructor(tag, id = '') {
    Object.assign(this, { tag, id, children: [], listeners: {}, text: '', className: '', hidden: false, value: '', checked: false,
      title: '', type: '', style: {}, attrs: {}, offsetWidth: 50, offsetHeight: 20 });
  }

  get firstChild() { return this.children[0] ?? null; }

  get textContent() { return this.text; }

  set textContent(value) {
    this.text = String(value);
    this.children = [];
  }

  appendChild(child) { this.children.push(child); return child; }

  removeChild(child) { this.children = this.children.filter((c) => c !== child); return child; }

  addEventListener(type, fn) { (this.listeners[type] ??= []).push(fn); }

  set innerHTML(value) { throw new Error(`innerHTML set to ${value}`); }

  set outerHTML(value) { throw new Error(`outerHTML set to ${value}`); }

  insertAdjacentHTML() { throw new Error('insertAdjacentHTML used'); }

  setAttribute(name, value) { this.attrs[name] = String(value); }

  getAttribute(name) { return this.attrs[name] ?? null; }

  getBoundingClientRect() { return { left: 0, top: 0, right: 900, bottom: 200, width: 900, height: 200 }; }

  focus() {}

  scrollIntoView() {}

  contains(node) { return this === node || this.children.some((c) => c.contains(node)); }

  all() { return [this, ...this.children.flatMap((c) => c.all())]; }
}

function dashboardAnswer(env, path, days) {
  if (path === '/admin/api/summary') return env.hub.metricsSummary();
  if (path.startsWith('/admin/api/history')) return env.hub.metricsHistory(days);
  if (path.startsWith('/admin/telemetry/summary')) return env.hub.telemetrySummary(days);
  if (path === '/admin/api/players') return env.hub.adminPlayers();
  if (path === '/admin/api/audit') return env.hub.adminAudit();
  if (path === '/admin/api/limits') return { limits: [] };
  if (path === '/admin/api/health') return { online: 'ok', bug_reports: 'ok', worker_build: 'test', protocol: 1 };
  return { reports: [], total: 0 };
}

async function runDashboard(env, tamper = () => {}) {
  resetAdminLimits();
  const nodes = new Proxy({}, { get: (all, id) => (all[id] ??= new FakeNode('div', String(id))) });
  nodes.range.value = '7';
  nodes.dash.hidden = true;
  const requests = [];
  const answer = (path) => {
    const body = JSON.parse(JSON.stringify(dashboardAnswer(env, path, 7)));
    tamper(path, body);
    return body;
  };
  const sandbox = {
    document: { getElementById: (id) => nodes[id], createElement: (tag) => new FakeNode(tag),
      createElementNS: (ns, tag) => new FakeNode(tag), createTextNode: (text) => new FakeNode('#text', String(text)),
      querySelectorAll: () => [], addEventListener() {}, hidden: false },
    window: { innerWidth: 1200, innerHeight: 800 },
    sessionStorage: { getItem: () => '', setItem() {}, removeItem() {} },
    fetch: async (path, options) => {
      requests.push({ path, options });
      return { status: 200, ok: true, json: async () => answer(path) };
    },
    setInterval: () => 1,
    clearInterval() {},
    encodeURIComponent,
    Date,
    Intl,
    Number,
    String,
    Object,
    Array,
    Promise,
    Error,
    Math,
  };
  runInNewContext(ADMIN_JS, sandbox);
  nodes.token.value = TOKEN;
  nodes.login.listeners.submit[0]({ preventDefault() {} });
  const settle = async () => {
    for (let i = 0; i < 5; i++) await new Promise((resolve) => setImmediate(resolve));
  };
  await settle();
  return { nodes, requests, settle };
}

test('the dashboard script writes every value as text, never as markup', async () => {
  const env = populated();
  const hostile = (value) => ({ value, count: 3 });
  const { nodes, requests, settle } = await runDashboard(env, (path, body) => {
    if (path.startsWith('/admin/api/summary')) {
      for (const key of ['platform', 'version', 'country']) body.live[key] = [hostile(PAYLOAD)];
      return;
    }
    if (!path.startsWith('/admin/api/history')) return;
    for (const key of ['platform', 'version', 'country', 'abuse', 'reject', 'mode']) body.dimensions[key] = [hostile(PAYLOAD)];
  });
  assert.equal(nodes.login.hidden, true);
  assert.equal(nodes.dash.hidden, false);
  nodes['tab-moderation'].listeners.click[0]({});
  await settle();
  assert.deepEqual([...new Set(requests.map((r) => r.path))].sort(),
    ['/admin/api/audit', '/admin/api/health', '/admin/api/history?days=7', '/admin/api/limits', '/admin/api/players',
      '/admin/api/reports', '/admin/api/summary', '/admin/telemetry/summary?days=7']);
  for (const request of requests) {
    assert.equal(JSON.stringify(request.options.headers), JSON.stringify({ Authorization: `Bearer ${TOKEN}` }));
    assert.equal(request.options.credentials, 'omit');
  }
  for (const id of ['d-platform', 'd-version', 'd-country', 'abuse', 'rejects', 'd-mode']) {
    const texts = nodes[id].all().map((n) => n.text);
    assert.ok(texts.some((t) => t.includes(PAYLOAD)), `${id}: the hostile value is shown as plain text`);
  }
});

test('the moderation routes need the token, check their ids and act: end, ban, unban, players and audit', async () => {
  const env = makeHub();
  const host = greeted(env, 1);
  const guest = greeted(env, 2);
  host.call('friends.add', { code: guest.who.player });
  guest.call('friends.accept', { player: host.who.player });
  host.call('pm.host', { slots: 2 });
  guest.call('invite.accept', { invite: host.call('invite.send', { player: guest.who.player }).invite });
  const diag = env.hub.metricsSummary().live_sessions[0].id;
  resetAdminLimits();
  const call = (path, method = 'POST', headers = bearer(TOKEN)) => handleAdmin(get(path, headers, method), ENV, source(env), quiet);

  for (const path of [`/admin/api/sessions/${diag}/end`, `/admin/api/players/${guest.who.player}/ban`, '/admin/api/players', '/admin/api/audit']) {
    const method = path.endsWith('end') || path.endsWith('ban') ? 'POST' : 'GET';
    assert.equal((await call(path, method, {})).status, 401, path);
    assert.equal((await call(path, method, bearer('wrong'))).status, 401, path);
  }
  assert.equal((await call(`/admin/api/sessions/${diag}/end`, 'GET')).status, 405);
  assert.equal((await call('/admin/api/players', 'POST')).status, 405);
  for (const path of ['/admin/api/sessions/ABCDEF012345/end', '/admin/api/sessions/abc/end', `/admin/api/sessions/${diag}0/end`,
    '/admin/api/players/abcd-efgh/ban', '/admin/api/players/AAAA-AAAA%27/unban', '/admin/api/players//ban']) {
    assert.equal((await call(path)).status, 400, path);
  }
  assert.equal((await call('/admin/api/sessions/000000000000/end')).status, 404);
  assert.equal((await call('/admin/api/players/ZZZZ-ZZZZ/ban')).status, 404);

  const listed = await (await call('/admin/api/players', 'GET')).json();
  assert.deepEqual(listed.players.map((p) => p.player).sort(), [host.who.player, guest.who.player].sort());
  assert.ok(listed.players.every((p) => p.session === diag && p.guest === 'base'));
  assert.doesNotMatch(JSON.stringify(listed), /token|[0-9a-f]{32,}|\d+\.\d+\.\d+\.\d+/);

  assert.deepEqual(await (await call(`/admin/api/sessions/${diag}/end`)).json(), { ended: true });
  assert.equal(guest.events('party.ended').at(-1).reason, 'removed');
  assert.equal(env.hub.stats().parties, 0);

  assert.deepEqual(await (await call(`/admin/api/players/${guest.who.player}/ban`)).json(), { banned: true });
  assert.deepEqual(guest.closedWith, { code: 4003, reason: 'banned' });
  assert.equal(env.connect(identity(2)).hello().code, 'banned');
  assert.deepEqual(await (await call(`/admin/api/players/${guest.who.player}/unban`)).json(), { banned: false });
  assert.equal(env.connect(identity(2)).hello().code, 'ok');

  const audit = await (await call('/admin/api/audit', 'GET')).json();
  assert.deepEqual(audit.events.map((e) => e.action), ['player_unban', 'player_ban', 'session_end']);
  assert.deepEqual(audit.events.map((e) => e.target), [guest.who.player, guest.who.player, diag]);
});

let server;
let base;

before(async () => {
  server = await startLobbyServer({ port: 0, adminToken: TOKEN });
  base = `127.0.0.1:${server.port}`;
});

after(async () => {
  await server.close();
});

test('the development server serves the dashboard and the routes, and takes telemetry over a real WebSocket', async () => {
  resetAdminLimits();
  const page = await fetch(`http://${base}/admin`);
  assert.equal(page.status, 200);
  assert.match(await page.text(), /Crackdown Recompiled · Admin/);
  assert.equal((await fetch(`http://${base}/admin/app.js`)).status, 200);
  assert.equal((await fetch(`http://${base}/admin/telemetry/summary`)).status, 401);
  assert.equal((await fetch(`http://${base}/admin/telemetry/summary`, { headers: bearer('nope') })).status, 401);
  assert.equal((await fetch(`http://${base}/health`)).status, 200);

  const who = identity(7);
  const ws = new WebSocket(`ws://${base}/`);
  const inbox = [];
  ws.addEventListener('message', (e) => {
    if (e.data !== 'pong') inbox.push(JSON.parse(e.data));
  });
  await new Promise((resolve, reject) => {
    ws.addEventListener('open', resolve, { once: true });
    ws.addEventListener('error', () => reject(new Error('handshake failed')), { once: true });
  });
  let seq = 0;
  const call = async (op, body) => {
    const mine = ++seq;
    ws.send(JSON.stringify({ op, seq: mine, ...body }));
    for (let i = 0; i < 200; i++) {
      const found = inbox.findIndex((m) => m.re === mine);
      if (found >= 0) return inbox.splice(found, 1)[0];
      await new Promise((resolve) => setTimeout(resolve, 10));
    }
    throw new Error('timed out');
  };
  assert.equal((await call('hello', { proto: PROTOCOL, game: GAME_ID, guest: 'base', build: 1, player: who.player, token: who.token,
    name: 'Net', version: '0.2.2', platform: 'Windows' })).code, 'ok');
  const wide = 'z'.repeat(48);
  const events = Array.from({ length: 12 }, (_, i) => ({ e: 'direct_result', t: i,
    f: { k0: wide, k1: wide, k2: wide, k3: wide, k4: wide, k5: wide, k6: wide, k7: String(i) } }));
  const body = { diag: DIAG, ctx: { game: GAME_ID, proto: PROTOCOL, version: '0.4.2', platform: 'Windows', os: '10', arch: 'x64', fp: 'ab',
    slot: 1, host: true, party: 1 }, events };
  assert.ok(JSON.stringify(body).length > 4096);
  const reply = await call('telemetry.batch', body);
  assert.deepEqual([reply.code, reply.accepted], ['ok', 12]);
  assert.equal(ws.readyState, WebSocket.OPEN);
  ws.close();

  const summary = await (await fetch(`http://${base}/admin/telemetry/summary?days=1`, { headers: bearer(TOKEN) })).json();
  assert.equal(summary.totals.client_events, 12);
  const session = await (await fetch(`http://${base}/admin/telemetry/session?diag=${DIAG}`, { headers: bearer(TOKEN) })).json();
  assert.equal(session.events.length, 12);
  assert.equal((await fetch(`http://${base}/admin/api/summary`)).status, 401);
  const metrics = await (await fetch(`http://${base}/admin/api/summary`, { headers: bearer(TOKEN) })).json();
  assert.equal(metrics.today.sessions, 1);
  assert.equal(metrics.today.unique_players, 1);
  const history = await (await fetch(`http://${base}/admin/api/history?days=365`, { headers: bearer(TOKEN) })).json();
  assert.equal(history.daily.length, 365);
});

test('without an admin token the development server serves no data', async () => {
  const bare = await startLobbyServer({ port: 0 });
  try {
    assert.equal((await fetch(`http://127.0.0.1:${bare.port}/admin`)).status, 200);
    for (const path of ['/admin/telemetry/summary', '/admin/api/reports']) {
      const response = await fetch(`http://127.0.0.1:${bare.port}${path}`, { headers: bearer(TOKEN) });
      assert.equal(response.status, 503, path);
    }
  } finally {
    await bare.close();
  }
});
