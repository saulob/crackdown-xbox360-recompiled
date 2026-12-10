// The private routes under /admin: the dashboard's static assets and its JSON routes. Every JSON route and download needs
// the CRACKDOWN_ADMIN_TOKEN secret as a Bearer header. No Cloudflare import, so Node runs it in the tests.
import { PROTECTION as LOBBY_PROTECTION } from './abuse.js';
import { ADMIN_CSS, ADMIN_HTML, ADMIN_JS } from './admin_page.js';
import { HISTORY_MAX_DAYS } from './metrics.js';
import { BUCKETS, LIMITS } from './protocol.js';
import { PROTECTION as REPORT_PROTECTION, RateLimiter, ipGroup } from './report_limits.js';
import { REPORT, dumpDownloadName, isTicket, logDownloadName, readStatusChange } from './reports.js';
import { sha256Hex } from './sha256.js';
import { TELEMETRY_LIMITS, isDiag } from './telemetry.js';

export const MIN_TOKEN_CHARS = 24;
export const ADMIN_TOKEN_NAME = 'CRACKDOWN_ADMIN_TOKEN';
export const DEFAULT_HISTORY_DAYS = 30;
// Must match the [[ratelimits]] of wrangler.toml.
export const EDGE_LIMITS = { websocket: { limit: 30, period: 60 }, reports: { limit: 20, period: 60 } };
const MAX_STATUS_BODY_BYTES = 2048;

const SECURITY_HEADERS = {
  'Cache-Control': 'no-store',
  'X-Content-Type-Options': 'nosniff',
  'Referrer-Policy': 'no-referrer',
  'X-Frame-Options': 'DENY',
  'Cross-Origin-Opener-Policy': 'same-origin',
  'Cross-Origin-Resource-Policy': 'same-origin',
  'Content-Security-Policy': "default-src 'none'; script-src 'self'; style-src 'self'; connect-src 'self'; img-src 'self'; " +
    "base-uri 'none'; form-action 'none'; frame-ancestors 'none'",
};

const ASSETS = {
  '/admin': [ADMIN_HTML, 'text/html; charset=utf-8'],
  '/admin/': [ADMIN_HTML, 'text/html; charset=utf-8'],
  '/admin/app.css': [ADMIN_CSS, 'text/css; charset=utf-8'],
  '/admin/app.js': [ADMIN_JS, 'text/javascript; charset=utf-8'],
};

export const isAdminPath = (pathname) => pathname === '/admin' || pathname.startsWith('/admin/');

export const adminEnabled = (env) => typeof env?.[ADMIN_TOKEN_NAME] === 'string' && env[ADMIN_TOKEN_NAME].length >= MIN_TOKEN_CHARS;

function reply(body, status, type, extra = {}) {
  return new Response(body, { status, headers: { ...SECURITY_HEADERS, 'Content-Type': type, ...extra } });
}

const json = (value, status = 200, extra = {}) => reply(JSON.stringify(value), status, 'application/json; charset=utf-8', extra);

// Compares digests so the time taken does not depend on where the texts differ.
export function tokenMatches(authorization, token) {
  if (typeof token !== 'string' || token.length < MIN_TOKEN_CHARS) return false;
  const given = typeof authorization === 'string' && authorization.startsWith('Bearer ') ? authorization.slice(7) : '';
  const a = sha256Hex(given);
  const b = sha256Hex(token);
  let diff = 0;
  for (let i = 0; i < a.length; i++) diff |= a.charCodeAt(i) ^ b.charCodeAt(i);
  return diff === 0;
}

// ?days=N for 1..max, else null; no parameter is the default range.
function dayRange(params, fallback, max) {
  const text = params.get('days');
  if (text === null) return fallback;
  if (!/^[1-9][0-9]{0,2}$/.test(text)) return null;
  const days = Number(text);
  return days <= max ? days : null;
}

export const summaryDays = (params) => dayRange(params, TELEMETRY_LIMITS.defaultDays, TELEMETRY_LIMITS.maxDays);
export const historyDays = (params) => dayRange(params, DEFAULT_HISTORY_DAYS, HISTORY_MAX_DAYS);

// The limits in force, read from the constants the services enforce.
export function configuredLimits() {
  const bucket = (spec) => `${spec.burst} at once, ${Number((spec.perSecond * 60).toFixed(2))} per minute`;
  const group = (area, specs) => Object.entries(specs).filter(([, spec]) => spec && typeof spec.burst === 'number')
    .map(([name, spec]) => ({ area, name, value: bucket(spec) }));
  const counts = (area, source, names) => names.map((name) => ({ area, name, value: String(source[name]) }));
  return {
    limits: [
      { area: 'Edge', name: 'websocket_upgrades', value: `${EDGE_LIMITS.websocket.limit} per ${EDGE_LIMITS.websocket.period} s per address` },
      { area: 'Edge', name: 'report_requests', value: `${EDGE_LIMITS.reports.limit} per ${EDGE_LIMITS.reports.period} s per address` },
      ...group('Online messages', BUCKETS),
      ...group('Online accounts and addresses', LOBBY_PROTECTION),
      ...counts('Online quotas', LIMITS, ['socketsPerIp', 'registrationsPerIpPerDay', 'friends', 'pendingInvites']),
      ...group('Bug report requests', REPORT_PROTECTION),
      ...group('Admin', { failed_sign_ins: REPORT_PROTECTION.adminFailures }),
      ...counts('Bug report quotas', REPORT,
        ['perAddressPerHour', 'perAddressPerDay', 'perDay', 'kept', 'dumpsKept', 'dumpBytes', 'logBytes']),
    ].filter((row) => row.name !== 'adminFailures'),
  };
}

const REPORTS_PATH = '/admin/api/reports';
const SESSIONS_PATH = '/admin/api/sessions/';
const PLAYERS_PATH = '/admin/api/players/';
const DIAG = /^[0-9a-f]{12}$/;
const PLAYER = /^[A-Z0-9]{4}-[A-Z0-9]{4}$/;

const FIXED = {
  '/admin/telemetry/summary': 'telemetry',
  '/admin/telemetry/session': 'telemetry_session',
  '/admin/api/summary': 'metrics',
  '/admin/api/history': 'history',
  '/admin/api/players': 'players',
  '/admin/api/sessions': 'sessions',
  '/admin/api/audit': 'audit',
  '/admin/api/health': 'health',
  '/admin/api/limits': 'limits',
  [REPORTS_PATH]: 'reports',
};

// The route behind a path, or null. Ids are checked after the token, before anything reads them.
function adminRoute(pathname) {
  if (Object.hasOwn(FIXED, pathname)) return { name: FIXED[pathname], methods: ['GET'] };
  if (pathname.startsWith(`${REPORTS_PATH}/`)) {
    const [id, rest, ...more] = pathname.slice(REPORTS_PATH.length + 1).split('/');
    const report = (name, methods) => ({ name, id, valid: isTicket, methods });
    if (more.length > 0) return null;
    if (rest === undefined) return report('report', ['GET', 'DELETE']);
    if (rest === 'log') return report('report_log', ['GET']);
    if (rest === 'dump') return report('report_dump', ['GET']);
    return rest === 'status' ? report('report_status', ['POST']) : null;
  }
  const tail = (prefix, action) => (pathname.startsWith(prefix) && pathname.endsWith(`/${action}`)
    ? pathname.slice(prefix.length, -action.length - 1) : null);
  const ended = tail(SESSIONS_PATH, 'end');
  if (ended !== null) return { name: 'session_end', id: ended, valid: (v) => DIAG.test(v), methods: ['POST'] };
  for (const action of ['ban', 'unban']) {
    const player = tail(PLAYERS_PATH, action);
    if (player !== null) return { name: `player_${action}`, id: player, valid: (v) => PLAYER.test(v), methods: ['POST'] };
  }
  return null;
}

async function saveStatus(request, ticket, reports) {
  const length = Number(request.headers.get('Content-Length') ?? 0);
  if (length > MAX_STATUS_BODY_BYTES) return json({ error: 'too_large' }, 413);
  const body = await request.text();
  if (new TextEncoder().encode(body).length > MAX_STATUS_BODY_BYTES) return json({ error: 'too_large' }, 413);
  let parsed = null;
  try {
    parsed = JSON.parse(body);
  } catch {
    return json({ error: 'bad_request', detail: 'invalid JSON' }, 400);
  }
  const { change, detail } = readStatusChange(parsed);
  if (!change) return json({ error: 'bad_request', detail }, 400);
  const saved = await reports.setStatus(ticket, change);
  return saved ? json(saved) : json({ error: 'not_found' }, 404);
}

async function reportRoute(request, route, reports) {
  if (route.name === 'reports') return json(await reports.list());
  if (route.name === 'report_status') return saveStatus(request, route.id, reports);
  if (request.method === 'DELETE') {
    return await reports.remove(route.id) ? json({ deleted: route.id }) : json({ error: 'not_found' }, 404);
  }
  const report = await reports.get(route.id);
  if (!report) return json({ error: 'not_found' }, 404);
  if (route.name === 'report') return json(report);
  if (route.name === 'report_dump') {
    const bytes = await reports.dumpContent(route.id);
    if (!bytes) return json({ error: 'not_found' }, 404);
    return reply(bytes, 200, 'application/octet-stream',
      { 'Content-Disposition': `attachment; filename="${dumpDownloadName(report)}"` });
  }
  return reply(report.log_text, 200, 'text/plain; charset=utf-8',
    { 'Content-Disposition': `attachment; filename="${logDownloadName(report)}"` });
}

async function onlineRoute(route, url, lobby) {
  const notFound = () => json({ error: 'not_found' }, 404);
  if (route.name === 'telemetry') {
    const days = summaryDays(url.searchParams);
    if (days === null) return json({ error: 'bad_request', detail: `days must be 1 to ${TELEMETRY_LIMITS.maxDays}` }, 400);
    return json(await lobby.summary(days));
  }
  if (route.name === 'telemetry_session') {
    const diag = url.searchParams.get('diag') ?? '';
    if (!isDiag(diag)) return json({ error: 'bad_request', detail: 'diag must be 12 lower-case hex characters' }, 400);
    const found = await lobby.session(diag);
    return found ? json(found) : notFound();
  }
  if (route.name === 'history') {
    const days = historyDays(url.searchParams);
    if (days === null) return json({ error: 'bad_request', detail: `days must be 1 to ${HISTORY_MAX_DAYS}` }, 400);
    return json(await lobby.metricsHistory(days));
  }
  if (route.name === 'metrics') return json(await lobby.metricsSummary());
  if (route.name === 'players') return json(await lobby.players());
  if (route.name === 'sessions') return json(await lobby.sessions());
  if (route.name === 'audit') return json(await lobby.audit());
  if (route.name === 'session_end') return (await lobby.endSession(route.id)) ? json({ ended: true }) : notFound();
  const banned = route.name === 'player_ban';
  return (await lobby.setBanned(route.id, banned)) ? json({ banned }) : notFound();
}

// One part failing is what this route reports, so neither store is allowed to fail the answer.
async function healthRoute(env, services) {
  const check = async (read) => {
    try {
      return await read() ?? 'ok';
    } catch {
      return 'unavailable';
    }
  };
  return json({
    ...services.info,
    online: await check(() => services.lobby.health()),
    bug_reports: await check(async () => { await services.reports.list(); return 'ok'; }),
    edge_websocket_limit: Boolean(env.WS_UPGRADE_LIMITER),
    edge_report_limit: Boolean(env.REPORT_LIMITER),
    generated: Date.now(),
  });
}

const failedSignIns = new RateLimiter(REPORT_PROTECTION.adminFailures);

export function resetAdminLimits() {
  failedSignIns.buckets.clear();
}

// A page of another site must not be able to drive the API with the admin's browser: the Bearer header already stops
// that, and a request that names another origin is refused as well.
const crossOrigin = (request, url) => {
  const origin = request.headers.get('Origin');
  return origin !== null && origin !== url.origin;
};

// services: { info: { service, protocol, worker_build },
//   lobby: { summary(days), session(diag), metricsSummary(), metricsHistory(days), players(), sessions(), audit(),
//            endSession(diag), setBanned(player, banned), health() },
//   reports: { list(), get(ticket), setStatus(ticket, change), remove(ticket), dumpContent(ticket) } },
// all promises and used only after the token matched.
export async function handleAdmin(request, env, services, log = () => {}, now = Date.now()) {
  const url = new URL(request.url);
  const route = adminRoute(url.pathname);
  const methods = route?.methods ?? ['GET'];
  if (!methods.includes(request.method)) return json({ error: 'method_not_allowed' }, 405, { Allow: methods.join(', ') });
  const asset = ASSETS[url.pathname];
  if (asset) return reply(asset[0], 200, asset[1]);
  if (!route) return json({ error: 'not_found' }, 404);
  if (crossOrigin(request, url)) return json({ error: 'origin_not_allowed' }, 403);
  if (!adminEnabled(env)) return json({ error: 'not_configured' }, 503);
  const address = ipGroup(request.headers.get('CF-Connecting-IP') ?? 'local');
  if (!failedSignIns.allows(address, now)) return json({ error: 'limit' }, 429, { 'Retry-After': '60' });
  if (!tokenMatches(request.headers.get('Authorization'), env[ADMIN_TOKEN_NAME])) {
    failedSignIns.take(address, now);
    return json({ error: 'unauthorized' }, 401, { 'WWW-Authenticate': 'Bearer' });
  }
  if (route.valid && !route.valid(route.id)) return json({ error: 'bad_request', detail: 'invalid id' }, 400);
  try {
    if (route.name === 'limits') return json(configuredLimits());
    if (route.name === 'health') return await healthRoute(env, services);
    if (route.name.startsWith('report')) return await reportRoute(request, route, services.reports);
    return await onlineRoute(route, url, services.lobby);
  } catch (error) {
    log(`admin: ${route.name} unavailable: ${error?.message ?? error}`);
    return json({ error: 'unavailable' }, 502);
  }
}
