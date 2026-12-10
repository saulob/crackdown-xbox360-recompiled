// The "crackdown" Worker (README.md): online play in CrackdownLobby and CrackdownMatch, bug reports in BugReportDesk,
// which keeps storage of its own. WebSockets use the Hibernation API: "ping" is answered without waking the object, so
// every socket's state is its attachment. The lobby and its rooms call each other one way, never awaiting a reply.
import { DurableObject } from 'cloudflare:workers';

import { handleAdmin, isAdminPath } from './admin.js';
import { BEACON_PATH, BeaconGate, beaconQuery, handleBeacon, parseBeacon } from './beacon.js';
import { COUNTRY_HEADER, handleUpgrade, limitedCount } from './edge.js';
import { Hub } from './hub.js';
import { LIMITS, PROTOCOL, RELAY, SERVICE, WORKER_BUILD } from './protocol.js';
import { handlePublic } from './report_api.js';
import { REPORT_PROTOCOL, ReportService } from './report_service.js';
import { MatchRoom } from './room.js';

class WorkerConn {
  constructor(ws, ctx = null) {
    this.ws = ws;
    this.ctx = ctx;
  }

  attachment() {
    return this.ws.deserializeAttachment() ?? null;
  }

  setAttachment(value) {
    try {
      this.ws.serializeAttachment(value);
    } catch {
      // A socket that already closed keeps no state.
    }
  }

  send(text) {
    this.ws.send(text);
  }

  sendBinary(bytes) {
    this.ws.send(bytes);
  }

  get bufferedAmount() {
    return this.ws.bufferedAmount;
  }

  close(code, reason) {
    this.ws.close(code, reason);
  }

  // The last "ping" the runtime answered without waking the object.
  lastActive() {
    return this.ctx?.getWebSocketAutoResponseTimestamp(this.ws)?.getTime() ?? 0;
  }
}

const sqlOf = (sql) => ({
  all: (query, ...args) => sql.exec(query, ...args).toArray(),
  get: (query, ...args) => sql.exec(query, ...args).toArray()[0],
  run: (query, ...args) => {
    sql.exec(query, ...args);
  },
});

// A one-way call into another object; a failure is logged, never awaited by the caller.
function oneWay(ctx, call, what) {
  ctx.waitUntil(Promise.resolve().then(call).catch((error) => console.log(`${what} failed: ${error?.message ?? error}`)));
}

export class CrackdownLobby extends DurableObject {
  constructor(ctx, env) {
    super(ctx, env);
    ctx.setWebSocketAutoResponse(new WebSocketRequestResponsePair('ping', 'pong'));
    // Every wake builds the hub again; knowing the stored alarm keeps it from being written again each time.
    ctx.blockConcurrencyWhile(async () => {
      this.hub = new Hub({
        sql: sqlOf(ctx.storage.sql),
        sockets: () => ctx.getWebSockets().map((ws) => new WorkerConn(ws)),
        now: () => Date.now(),
        setAlarm: (ms) => ctx.storage.setAlarm(ms),
        log: (text) => console.log(text),
        room: (id, method, ...args) =>
          oneWay(ctx, () => env.MATCH.get(env.MATCH.idFromName(id))[method](...args), `room ${method}`),
      }, { alarmAt: await ctx.storage.getAlarm() });
    });
  }

  async fetch(request) {
    const url = new URL(request.url);
    // Upgrades come from players; only the Worker's own internal requests (never upgrades) reach the admin and read routes.
    if (request.headers.get('Upgrade')?.toLowerCase() !== 'websocket') {
      return url.pathname.startsWith('/admin-op/') ? this.adminRoute(request) : this.telemetryRoute(request);
    }
    this.hub.edgeLimited(limitedCount(request.headers));
    const first = this.hub.admit(request.headers.get('CF-Connecting-IP') ?? '', request.headers.get(COUNTRY_HEADER) ?? '');
    if (!first) return new Response('Too many connections from this address', { status: 429 });
    const [client, server] = Object.values(new WebSocketPair());
    this.ctx.acceptWebSocket(server);
    server.serializeAttachment(first);
    return new Response(null, { status: 101, webSocket: client });
  }

  // Moderation and reads of the Worker's admin routes (admin.js), which have checked the token already.
  async adminRoute(request) {
    const url = new URL(request.url);
    const [, , op, id] = url.pathname.split('/');
    if (op === 'players') return Response.json(this.hub.adminPlayers());
    if (op === 'audit') return Response.json(this.hub.adminAudit());
    if (op === 'sessions') return Response.json(this.hub.adminSessions());
    if (op === 'health') return Response.json({ status: this.hub.health() });
    if (request.method !== 'POST') return new Response('Not found', { status: 404 });
    if (op === 'end') return Response.json({ ok: this.hub.adminEndSession(id) });
    if (op === 'ban' || op === 'unban') return Response.json({ ok: this.hub.adminSetBanned(id, op === 'ban') });
    return new Response('Not found', { status: 404 });
  }

  // The telemetry reads of the Worker's admin routes (admin.js), which have checked the token already, and the Connection
  // Test beacon (beacon.js), which the Worker has checked and limited already.
  async telemetryRoute(request) {
    const url = new URL(request.url);
    try {
      if (url.pathname === '/telemetry/summary') return Response.json(this.hub.telemetrySummary(Number(url.searchParams.get('days'))));
      if (url.pathname === BEACON_PATH) {
        const beacon = parseBeacon(url.searchParams);
        if (!beacon) return new Response(null, { status: 400 });
        this.hub.telemetryBeacon(beacon);
        return new Response(null, { status: 204 });
      }
      if (url.pathname === '/metrics/summary') return Response.json(this.hub.metricsSummary());
      if (url.pathname === '/metrics/history') return Response.json(this.hub.metricsHistory(Number(url.searchParams.get('days'))));
      if (url.pathname === '/telemetry/session') {
        const found = this.hub.telemetrySession(url.searchParams.get('diag') ?? '');
        return found ? Response.json(found) : Response.json({ error: 'not_found' }, { status: 404 });
      }
    } catch (error) {
      console.log(`telemetry read failed: ${error?.message ?? error}`);
      return Response.json({ error: 'unavailable' }, { status: 502 });
    }
    return new Response('Not found', { status: 404 });
  }

  webSocketMessage(ws, message) {
    if (typeof message !== 'string' || message.length > LIMITS.telemetryFrameBytes) {
      ws.close(1009, 'text frames up to the size limit only');
      return;
    }
    this.hub.message(new WorkerConn(ws), message);
  }

  webSocketClose(ws, code) {
    this.hub.closed(new WorkerConn(ws));
    try {
      ws.close(code === 1005 ? 1000 : code, 'closed');
    } catch {
      // Already closed.
    }
  }

  webSocketError(ws) {
    this.hub.closed(new WorkerConn(ws));
  }

  alarm() {
    this.hub.alarm();
  }

  // Reports from a match room (RPC).
  roomMember(match, slot, state, generation, seq) {
    this.hub.roomMember(match, slot, state, generation, seq);
  }

  roomLeft(match, slot, reason, seq) {
    this.hub.roomLeft(match, slot, reason, seq);
  }

  roomEnded(match, reason, seq) {
    this.hub.roomEnded(match, reason, seq);
  }

  roomEvent(diag, event, fields) {
    this.hub.roomEvent(diag, event, fields);
  }

  roomAbuse(entries) {
    this.hub.roomAbuse(entries);
  }

  roomRelay(frames, bytes) {
    this.hub.roomRelay(frames, bytes);
  }
}

export class CrackdownMatch extends DurableObject {
  constructor(ctx, env) {
    super(ctx, env);
    ctx.setWebSocketAutoResponse(new WebSocketRequestResponsePair('ping', 'pong'));
    ctx.blockConcurrencyWhile(async () => {
      this.room = new MatchRoom({
        sql: sqlOf(ctx.storage.sql),
        sockets: () => ctx.getWebSockets().map((ws) => new WorkerConn(ws, ctx)),
        now: () => Date.now(),
        setAlarm: (ms) => ctx.storage.setAlarm(ms),
        log: (text) => console.log(text),
        hub: (method, ...args) =>
          oneWay(ctx, () => env.LOBBY.get(env.LOBBY.idFromName('global'))[method](...args), `hub ${method}`),
        destroy: () => ctx.storage.deleteAll(),
      }, { alarmAt: await ctx.storage.getAlarm() });
    });
  }

  async fetch(request) {
    const first = this.room.admit(request.headers.get('CF-Connecting-IP') ?? '');
    if (!first) return new Response('Too many connections', { status: 429 });
    const [client, server] = Object.values(new WebSocketPair());
    this.ctx.acceptWebSocket(server);
    server.serializeAttachment(first);
    this.room.accepted();
    return new Response(null, { status: 101, webSocket: client });
  }

  webSocketMessage(ws, message) {
    const conn = new WorkerConn(ws, this.ctx);
    if (message instanceof ArrayBuffer) {
      this.room.relay(conn, new Uint8Array(message));
      return;
    }
    if (typeof message !== 'string' || message.length > LIMITS.frameBytes) {
      ws.close(1009, 'text frames up to the size limit only');
      return;
    }
    this.room.message(conn, message);
  }

  webSocketClose(ws, code) {
    this.room.closed(new WorkerConn(ws, this.ctx));
    try {
      ws.close(code === 1005 ? 1000 : code, 'closed');
    } catch {
      // Already closed.
    }
  }

  webSocketError(ws) {
    this.room.closed(new WorkerConn(ws, this.ctx));
  }

  alarm() {
    this.room.alarm();
  }

  // Commands from the directory (RPC).
  apply(spec) {
    this.room.apply(spec);
  }

  end(match, reason) {
    this.room.end(match, reason);
  }
}

export class BugReportDesk extends DurableObject {
  constructor(ctx, env) {
    super(ctx, env);
    const sql = ctx.storage.sql;
    ctx.blockConcurrencyWhile(async () => {
      this.service = new ReportService({
        sql: {
          ...sqlOf(sql),
          // Crash dump chunks are bytes; the runtime binds an ArrayBuffer, not a view.
          run: (query, ...args) => {
            sql.exec(query, ...args.map((arg) => (arg instanceof Uint8Array ? arg.buffer.slice(arg.byteOffset, arg.byteOffset + arg.byteLength) : arg)));
          },
          transaction: (work) => ctx.storage.transactionSync(work),
        },
        now: () => Date.now(),
        randomBytes: (count) => crypto.getRandomValues(new Uint8Array(count)),
        log: (text) => console.log(text),
      });
    });
  }

  submit(report, address, dump) {
    return this.service.submit(report, address, dump);
  }

  statuses(claims, address) {
    return this.service.statuses(claims, address);
  }

  read(claim, address) {
    return this.service.read(claim, address);
  }

  feedback(message, address) {
    return this.service.feedback(message, address);
  }

  dumpStart(claim, address) {
    return this.service.dumpStart(claim, address);
  }

  dumpChunk(claim, offset, bytes, address) {
    return this.service.dumpChunk(claim, offset, bytes, address);
  }

  dumpEnd(claim, address) {
    return this.service.dumpEnd(claim, address);
  }

  dumpContent(ticket) {
    return this.service.dumpContent(ticket);
  }

  list() {
    return this.service.list();
  }

  get(ticket) {
    return this.service.get(ticket);
  }

  setStatus(ticket, change) {
    return this.service.setStatus(ticket, change);
  }

  remove(ticket) {
    return this.service.remove(ticket);
  }
}

const json = (body, status = 200) =>
  Response.json(body, { status, headers: { 'X-Content-Type-Options': 'nosniff', 'Cache-Control': 'no-store' } });

const ROOM_PATH = /^\/match\/([0-9a-f]{16})$/;
const REPORT_PATH = /^\/v1\/reports(\/|$)/;
const INFO = { service: SERVICE, protocol: PROTOCOL, worker_build: WORKER_BUILD };
const beaconGate = new BeaconGate();

export default {
  async fetch(request, env) {
    const url = new URL(request.url);
    if (request.headers.get('Upgrade')?.toLowerCase() === 'websocket') {
      const room = ROOM_PATH.exec(url.pathname)?.[1];
      if (room) return handleUpgrade(request, env, env.MATCH.get(env.MATCH.idFromName(room)));
      if (url.pathname !== '/') return handleUpgrade(request, env, { fetch: async () => json({ error: 'not_found' }, 404) });
      return handleUpgrade(request, env, env.LOBBY.get(env.LOBBY.idFromName('global')), { reportsLimited: true });
    }
    const lobby = () => env.LOBBY.get(env.LOBBY.idFromName('global'));
    const desk = () => env.REPORTS.get(env.REPORTS.idFromName('global'));
    const log = (text) => console.log(text);
    if (REPORT_PATH.test(url.pathname)) return handlePublic(request, env, desk(), log);
    if (url.pathname === BEACON_PATH) {
      return handleBeacon(request, {
        gate: beaconGate,
        address: request.headers.get('CF-Connecting-IP') ?? '',
        record: async (beacon) => {
          const response = await lobby().fetch(new Request(`https://lobby.internal${BEACON_PATH}?${beaconQuery(beacon)}`));
          if (!response.ok) throw new Error(`lobby answered ${response.status}`);
        },
        log,
      });
    }
    if (isAdminPath(url.pathname)) {
      const read = async (path, init) => {
        const response = await lobby().fetch(new Request(`https://lobby.internal${path}`, init));
        if (response.status === 404) return null;
        if (!response.ok) throw new Error(`lobby answered ${response.status}`);
        return response.json();
      };
      return handleAdmin(request, env, { info: INFO, reports: desk(), lobby: {
        summary: (days) => read(`/telemetry/summary?days=${days}`),
        session: (diag) => read(`/telemetry/session?diag=${diag}`),
        metricsSummary: () => read('/metrics/summary'),
        metricsHistory: (days) => read(`/metrics/history?days=${days}`),
        players: () => read('/admin-op/players'),
        sessions: () => read('/admin-op/sessions'),
        audit: () => read('/admin-op/audit'),
        health: async () => (await read('/admin-op/health'))?.status,
        endSession: async (diag) => (await read(`/admin-op/end/${diag}`, { method: 'POST' }))?.ok === true,
        setBanned: async (player, banned) => (await read(`/admin-op/${banned ? 'ban' : 'unban'}/${player}`, { method: 'POST' }))?.ok === true,
      } }, log);
    }
    if (request.method === 'GET' && (url.pathname === '/' || url.pathname === '/health')) {
      return json({ ...INFO, status: 'ok', relay_supported: true, relay_max_payload: RELAY.maxPayload,
        bug_report_protocol: REPORT_PROTOCOL });
    }
    return json({ error: 'not_found' }, 404);
  },
};
