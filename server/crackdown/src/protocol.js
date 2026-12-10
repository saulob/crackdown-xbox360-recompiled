import { sha256Hex } from './sha256.js';

export const SERVICE = 'crackdown';
export const PROTOCOL = 1;
// Crackdown's co-op session holds two players. Rooms, relay frames and telemetry carry up to ROOM_SLOTS seats, the limit
// of the wire format; the directory never seats more than MAX_PARTY.
export const MAX_PARTY = 2;
export const ROOM_SLOTS = 4;
export const GAME_ID = 'crackdown-recompiled-pc';
// Base (title update 0) and Title Update 6 are separate recompilations whose network traffic is not known to interoperate.
export const GUESTS = ['base', 'tu6'];

// Installed downloadable content a session can require, as announced in hello `content`.
export const CONTENT = { free_for_all: 1, four_play: 2, getting_busy: 4, keys_to_the_city: 8 };
export const CONTENT_MASK = 0xf;
export const PRIVACY = ['public', 'friends', 'private'];
export const DEFAULT_MODE = 'campaign';

export const LIMITS = {
  frameBytes: 4096,
  telemetryFrameBytes: 8192 + 128,
  nameChars: 16,
  versionChars: 16,
  platformChars: 16,
  lanCandidates: 4,
  friends: 200,
  pendingOut: 50,
  pendingIn: 50,
  requestDays: 14,
  registrationsPerIpPerDay: 20,
  socketsPerIp: 16,
  graceMs: 30000,
  playerMatchMs: 180000,
  inviteMs: 120000,
  pendingInvites: 8,
  partyIdleMs: 30 * 60 * 1000,
  roomIdleMs: 60000,
  helloMs: 10000,
  silenceMs: 45000,
  tombstoneMs: 3600 * 1000,
  roomSockets: 2 * ROOM_SLOTS + 2,
  ruleFields: 8,
  searchResults: 20,
  matchMaxMs: 4 * 3600 * 1000,
  lobbyPlayers: 50,
  lobbySessions: 50,
  adminSessions: 200,
  adminPlayers: 200,
  modeChars: 24,
};

export const BUCKETS = {
  any: { burst: 60, perSecond: 20 },
  social: { burst: 10, perSecond: 1 },
  signal: { burst: 40, perSecond: 5 },
  search: { burst: 6, perSecond: 1 },
  telemetry: { burst: 6, perSecond: 0.2 },
  telemetryAll: { burst: 120, perSecond: 10 },
  beacon: { burst: 6, perSecond: 0.2 },
  beaconAll: { burst: 60, perSecond: 5 },
};

export const WORKER_BUILD = '2026-12-10-crackdown1';

// Binary relay frames: magic "SR", version, type, src slot, dst slot, token (u32), sequence (u32), payload length (u16),
// payload.
export const RELAY = {
  version: 2,
  data: 1,
  headerBytes: 16,
  maxPayload: 1472,
  connection: { packets: { burst: 1600, perSecond: 800 }, bytes: { burst: 512 * 1024, perSecond: 256 * 1024 } },
  match: { packets: { burst: 4800, perSecond: 2400 }, bytes: { burst: 1536 * 1024, perSecond: 768 * 1024 } },
  overrunsToClose: 256,
  invalid: { burst: 200, perSecond: 5 },
  bufferedBytes: 256 * 1024,
  loggedForwards: 3,
  loggedDrops: 3,
  reportMs: 60 * 1000,
};

export const CAPABILITIES = {
  protocol_version: PROTOCOL,
  worker_build: WORKER_BUILD,
  public_endpoints: true,
  relay_supported: true,
  relay_max_payload: RELAY.maxPayload,
  relay_frame_version: RELAY.version,
  max_party: MAX_PARTY,
  public_lobby: true,
  game_presence: true,
  public_sessions: true,
  content_mask: CONTENT_MASK,
};

// The header of one relay frame, or the reason it is not one. The payload is never looked at.
export function parseRelayFrame(bytes) {
  if (!(bytes instanceof Uint8Array)) return { error: 'not_binary' };
  if (bytes.length < 4) return { error: 'truncated' };
  if (bytes[0] !== 0x53 || bytes[1] !== 0x52) return { error: 'bad_magic' };
  if (bytes[2] !== RELAY.version) return { error: 'bad_version' };
  if (bytes[3] !== RELAY.data) return { error: 'bad_type' };
  if (bytes.length < RELAY.headerBytes) return { error: 'truncated' };
  const view = new DataView(bytes.buffer, bytes.byteOffset, bytes.byteLength);
  const length = view.getUint16(14);
  if (length > RELAY.maxPayload || bytes.length > RELAY.headerBytes + RELAY.maxPayload) return { error: 'oversized' };
  if (length === 0 || bytes.length !== RELAY.headerBytes + length) return { error: 'bad_length' };
  return { type: bytes[3], src: bytes[4], dst: bytes[5], token: view.getUint32(6), seq: view.getUint32(10), length };
}

export function encodeRelayFrame(src, dst, token, seq, payload) {
  const bytes = new Uint8Array(RELAY.headerBytes + payload.length);
  const view = new DataView(bytes.buffer);
  bytes.set([0x53, 0x52, RELAY.version, RELAY.data, src, dst]);
  view.setUint32(6, token >>> 0);
  view.setUint32(10, seq >>> 0);
  view.setUint16(14, payload.length);
  bytes.set(payload, RELAY.headerBytes);
  return bytes;
}

export const isObject = (v) => v !== null && typeof v === 'object' && !Array.isArray(v);
export const isInt = (v, lo, hi) => Number.isInteger(v) && v >= lo && v <= hi;

export function takeToken(bucket, spec, now, cost = 1) {
  const [tokens, last] = bucket ?? [spec.burst, now];
  const refilled = Math.min(spec.burst, tokens + ((now - last) / 1000) * spec.perSecond);
  if (refilled < cost) return null;
  return [refilled - cost, now];
}

// Packets and bytes both have to fit; nothing is taken from either when one does not.
export function takeRelayBudget(budget, spec, now, bytes) {
  const packets = takeToken(budget.packets, spec.packets, now);
  const volume = packets && takeToken(budget.bytes, spec.bytes, now, bytes);
  if (!volume) return false;
  budget.packets = packets;
  budget.bytes = volume;
  return true;
}

const PLAYER_ALPHABET = 'ABCDEFGHJKLMNPQRSTUVWXYZ23456789';

export class ProtocolError extends Error {
  constructor(code, detail = '') {
    super(detail || code);
    this.code = code;
  }
}

export const fail = (code, detail) => {
  throw new ProtocolError(code, detail);
};

export const tokenHash = (token) => sha256Hex(`crackdown-token:${token}`);
export const joinTokenHash = (token) => sha256Hex(`crackdown-join:${token}`);

// The public id is also the friend code. Must match DerivePlayerId in src/online/identity.cpp.
export function playerIdFor(token) {
  const digest = sha256Hex(`crackdown-player-id:${token}`);
  let id = '';
  for (let i = 0; i < 8; i++) {
    id += PLAYER_ALPHABET[parseInt(digest.slice(i * 2, i * 2 + 2), 16) % PLAYER_ALPHABET.length];
    if (i === 3) id += '-';
  }
  return id;
}

export function normalizeFriendCode(value) {
  if (typeof value !== 'string') fail('bad_request', 'code expected');
  const compact = value.toUpperCase().replace(/[\s-]/g, '');
  if (compact.length !== 8 || [...compact].some((c) => !PLAYER_ALPHABET.includes(c))) fail('bad_request', 'malformed code');
  return `${compact.slice(0, 4)}-${compact.slice(4)}`;
}

export function cleanName(value) {
  if (typeof value !== 'string') fail('bad_request', 'name expected');
  const name = value.replace(/[^A-Za-z0-9_-]/g, '').slice(0, LIMITS.nameChars);
  return name || 'Player';
}

export function cleanLabel(value, maxChars) {
  if (value === undefined) return '';
  if (typeof value !== 'string') fail('bad_request', 'text expected');
  return value.replace(/[^A-Za-z0-9 ._+-]/g, '').slice(0, maxChars);
}

export function parseHello(message) {
  if (message.game !== GAME_ID) fail('other_game', 'this service is for another game');
  if (message.proto !== PROTOCOL) fail('proto', 'protocol version not supported');
  if (!GUESTS.includes(message.guest)) fail('bad_guest', 'unknown game build');
  if (!Number.isInteger(message.build) || message.build < 0 || message.build > 0xffff) {
    fail('bad_request', 'build expected');
  }
  const content = message.content ?? 0;
  if (!Number.isInteger(content) || content < 0 || content > 0xffffffff) fail('bad_request', 'content expected');
  if (typeof message.token !== 'string' || !/^[0-9a-f]{64}$/.test(message.token)) {
    fail('bad_request', 'token expected');
  }
  if (message.player !== playerIdFor(message.token)) fail('unauthorized', 'player id does not match');
  return {
    player: message.player,
    hash: tokenHash(message.token),
    name: cleanName(message.name ?? 'Player'),
    guest: message.guest,
    build: message.build,
    content: content & CONTENT_MASK,
    version: cleanLabel(message.version, LIMITS.versionChars),
    platform: cleanLabel(message.platform, LIMITS.platformChars),
    presence: message.presence !== false,
    relay: message.relay === true,
  };
}

export function ipv4Kind(ip) {
  const m = typeof ip === 'string' ? /^(\d{1,3})\.(\d{1,3})\.(\d{1,3})\.(\d{1,3})$/.exec(ip) : null;
  if (!m) return null;
  const [a, b, c, d] = m.slice(1).map(Number);
  if ([a, b, c, d].some((n) => n > 255)) return null;
  if (a === 127) return 'loopback';
  if (a === 0 || a >= 224) return 'reserved';
  if (a === 100 && b >= 64 && b <= 127) return 'carrier';
  if (a === 10 || (a === 172 && b >= 16 && b <= 31) || (a === 192 && b === 168) || (a === 169 && b === 254)) {
    return 'private';
  }
  return 'public';
}

export function parseMatchHello(message) {
  if (message.proto !== PROTOCOL) fail('proto', 'protocol version not supported');
  if (typeof message.match !== 'string' || !/^[0-9a-f]{16}$/.test(message.match)) fail('bad_request', 'match expected');
  if (!isInt(message.slot, 1, 255)) fail('bad_request', 'slot expected');
  if (typeof message.token !== 'string' || !/^[0-9a-f]{32}$/.test(message.token)) fail('bad_request', 'token expected');
  const seen = message.generation_seen ?? 0;
  if (!isInt(seen, 0, 0x7fffffff)) fail('bad_request', 'generation_seen expected');
  return { match: message.match, slot: message.slot, token: message.token, relay: message.relay === true, generationSeen: seen };
}

export function parseEndpoint(message) {
  if (!Number.isInteger(message.port) || message.port < 1024 || message.port > 65535) {
    fail('bad_request', 'port expected');
  }
  const lan = message.lan ?? [];
  if (!Array.isArray(lan) || lan.length > LIMITS.lanCandidates) fail('bad_request', 'lan expected');
  for (const ip of lan) {
    const kind = ipv4Kind(ip);
    if (kind !== 'loopback' && kind !== 'private') fail('bad_request', 'lan address expected');
  }
  // The sender's gameplay socket as STUN saw it: the endpoint a peer elsewhere can punch. Only the pair means anything,
  // and this service never sees UDP, so it passes it on as the sender's own claim.
  let publicIp = '';
  let publicPort = 0;
  if (message.public_ip !== undefined || message.public_port !== undefined) {
    if (typeof message.public_ip !== 'string' || ipv4Kind(message.public_ip) !== 'public') {
      fail('bad_request', 'public_ip expected');
    }
    if (!Number.isInteger(message.public_port) || message.public_port < 1 || message.public_port > 65535) {
      fail('bad_request', 'public_port expected');
    }
    publicIp = message.public_ip;
    publicPort = message.public_port;
  }
  return { port: message.port, lan: [...lan], publicIp, publicPort };
}

// Per-address limits group an IPv4-mapped IPv6 address with its IPv4 address and other IPv6 clients by their /64.
export function ipGroup(ip) {
  if (typeof ip !== 'string' || !ip.includes(':')) return String(ip);
  const mapped = /^::ffff:(\d{1,3}(?:\.\d{1,3}){3})$/i.exec(ip);
  if (mapped) return mapped[1];
  const [head, tail] = ip.split('::');
  const before = head ? head.split(':') : [];
  const after = tail ? tail.split(':') : [];
  const gap = tail === undefined ? [] : Array(Math.max(0, 8 - before.length - after.length)).fill('0');
  return [...before, ...gap, ...after].slice(0, 4).map((g) => g.toLowerCase().replace(/^0+(?=.)/, '')).join(':');
}
export const isLocalAddress = (ip) => ip === '::1' || ipv4Kind(ip) === 'loopback';

export function compatibleGuests(a, b) {
  return Boolean(a && b) && a.guest === b.guest && a.build === b.build;
}

// The content bits a session runs with that this player lacks.
export const missingContent = (player, requires) => (requires & CONTENT_MASK) & ~((player?.content ?? 0) & CONTENT_MASK);

// The content bits this player has that the session does not run with.
export const extraContent = (player, requires) => ((player?.content ?? 0) & CONTENT_MASK) & ~(requires & CONTENT_MASK);

// Both machines simulate both players, so a session and everyone in it must run with the same content. The reason code of
// the difference, or '' when there is none; Getting Busy alone has its own code because the player can switch it.
export function contentRefusal(player, requires) {
  const missing = missingContent(player, requires);
  const extra = extraContent(player, requires);
  const rest = (missing | extra) & ~CONTENT.getting_busy;
  if (rest) return missing & ~CONTENT.getting_busy ? 'content_missing' : 'content_mismatch';
  return missing | extra ? 'getting_busy_mismatch' : '';
}

// A player may join a session only from the same build and with exactly the content the session runs with.
export function canJoinSession(player, session) {
  return compatibleGuests(player, session) && contentRefusal(player, session.requires ?? 0) === '';
}

// `requires` is the content the host runs with and must always be stated: a missing advertisement is not "no content".
export function parseSessionSettings(message) {
  const privacy = message.privacy ?? 'friends';
  if (!PRIVACY.includes(privacy)) fail('bad_request', 'privacy expected');
  const mode = message.mode ?? DEFAULT_MODE;
  if (typeof mode !== 'string' || !new RegExp(`^[a-z0-9_]{1,${LIMITS.modeChars}}$`).test(mode)) fail('bad_request', 'mode expected');
  const requires = message.requires;
  if (!Number.isInteger(requires) || requires < 0 || requires > CONTENT_MASK) fail('bad_request', 'requires expected');
  return { privacy, mode, requires };
}

export function parseGamePresence(message) {
  if (typeof message.open !== 'boolean') fail('bad_request', 'open expected');
  return message.open;
}

export function parseLobbyPublish(message) {
  if (typeof message.visible !== 'boolean') fail('bad_request', 'visible expected');
  return message.visible;
}

// The revision the client already holds, if it sent one.
export function parseLobbyRevision(message) {
  if (message.rev === undefined) return null;
  if (!Number.isSafeInteger(message.rev) || message.rev < 0) fail('bad_request', 'rev expected');
  return message.rev;
}
