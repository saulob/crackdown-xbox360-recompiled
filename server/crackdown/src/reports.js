// Problem reports filed from the launcher's Bug Report page (docs/bug-reports.md). A filed report holds only the fields
// below, all of them shown to the player first. Who filed it stays apart: the quota keeps salted hashes of the
// connection's address for a day, and ownership is a random receipt of which only a salted hash is kept.
import { digestsMatch, sha256Hex } from './sha256.js';

export const REPORT = {
  bodyBytes: 192 * 1024,
  descriptionChars: 500,
  descriptionMinChars: 10,
  logBytes: 64 * 1024,
  metadataChars: 64,
  previewChars: 140,
  perAddressPerHour: 3,
  perAddressPerDay: 10,
  perDay: 300,
  kept: 500,
  messageChars: 500,
  statusBatch: 30,
  statusKept: 5000,
  // Real crash dumps are thread stacks and module lists without the heap; this leaves room for more threads.
  dumpBytes: 8 * 1024 * 1024,
  dumpMinBytes: 32,
  dumpChunkBytes: 64 * 1024,
  dumpsKept: 100,
  dumpPendingMs: 24 * 3600 * 1000,
};

export const REPORT_STATUSES = ['new', 'investigating', 'awaiting_player_test', 'fixed', 'cannot_reproduce', 'duplicate', 'closed'];
export const AWAITING_TEST = 'awaiting_player_test';
export const TEST_RESULTS = ['fixed', 'not_fixed'];

const HOUR_MS = 3600 * 1000;
const DAY_MS = 24 * HOUR_MS;
const LOG_FILE = /^(crackdown_(?:[0-9]{1,9}|[0-9]{8}-[0-9]{6}-p[0-9]+-[0-9a-fA-F]{4}(?:_[0-9]+)?))(?:\.[0-9]{1,9})?\.log$/;
const VERSION = /^[0-9A-Za-z][0-9A-Za-z.+-]{0,63}$/;
const TITLE_ID = /^(?:[0-9A-Fa-f]{8})?$/;
const MEDIA_ID = /^(?:[0-9A-Fa-f]{8})?$/;
const TICKET = /^CDN-[A-HJ-NP-Z2-9]{6}$/;
const RECEIPT = /^[0-9a-f]{64}$/;
const STATUS_FIELDS = new Set(['status', 'fixed_version', 'player_message']);
const FEEDBACK_FIELDS = new Set(['ticket', 'receipt', 'revision', 'result', 'launcher_version', 'game_build']);
const TICKET_ALPHABET = 'ABCDEFGHJKLMNPQRSTUVWXYZ23456789';
const ENVELOPE = new Set(['op', 'seq']);
const DUMP_KEYS = new Set(['dump_file', 'dump_bytes']);
// A client that may retry after a lost response names its own idempotency key and receipt, so a resend returns the
// original report instead of filing a second one. Only salted hashes are stored.
const IDEMPOTENCY = new Set(['client_key', 'receipt']);

// CDN-XXXXXX from six random bytes; the alphabet has 32 letters, so each byte maps without bias.
export const ticketCode = (bytes) => `CDN-${Array.from(bytes.subarray(0, 6), (b) => TICKET_ALPHABET[b % 32]).join('')}`;

export const isTicket = (text) => typeof text === 'string' && TICKET.test(text);

// The dump of a log is named after it (attempt 1 is "<stem>.dmp", later attempts "<stem>_<n>.dmp"); the server never
// takes the launcher's word for the name.
export function dumpNameMatches(logFile, dumpFile) {
  if (typeof dumpFile !== 'string') return false;
  const stem = LOG_FILE.exec(logFile)?.[1];
  if (!stem) return false;
  return dumpFile === `${stem}.dmp` ||
    (dumpFile.startsWith(`${stem}_`) && /^[0-9]+\.dmp$/.test(dumpFile.slice(stem.length + 1)));
}

// Built from the two validated names only, so nothing the client sent beyond them reaches a header.
export function logDownloadName(report) {
  if (!isTicket(report.ticket)) return 'crackdown-report.log';
  return LOG_FILE.test(report.log_file) ? `${report.ticket}-${report.log_file}` : `${report.ticket}.log`;
}

export function dumpDownloadName(report) {
  const stem = LOG_FILE.exec(report.log_file)?.[1];
  if (!isTicket(report.ticket) || !stem) return `${report.ticket}.dmp`;
  return `${report.ticket}-${stem}.dmp`;
}

const utf8Bytes = (text) => new TextEncoder().encode(text).length;

// What the launcher's filter leaves in text: line feeds and tabs, no other control characters, no carriage returns.
// eslint-disable-next-line no-control-regex
const HAS_FORBIDDEN = /[\u0000-\u0008\u000b-\u001f\u007f-\u009f]/;
// eslint-disable-next-line no-control-regex
const HAS_CONTROL = /[\u0000-\u001f\u007f-\u009f]/;

const MINIDUMP_MAGIC = [0x4d, 0x44, 0x4d, 0x50];
export const isMinidump = (bytes) => bytes.length >= MINIDUMP_MAGIC.length && MINIDUMP_MAGIC.every((b, i) => bytes[i] === b);

class Refusal extends Error {
  constructor(code, detail) {
    super(detail);
    this.code = code;
  }
}

function text(msg, field, maxChars, { optional = false, pattern = null } = {}) {
  let value = msg[field];
  if (value === undefined && optional) value = '';
  if (typeof value !== 'string' || HAS_CONTROL.test(value) || value !== value.trim()) throw new Refusal('bad_request', field);
  if (!value && !optional) throw new Refusal('bad_request', field);
  if (Array.from(value).length > maxChars) throw new Refusal('too_large', field);
  if (value && pattern && !pattern.test(value)) throw new Refusal('bad_request', field);
  return value;
}

function description(msg) {
  const value = msg.description;
  if (typeof value !== 'string' || HAS_FORBIDDEN.test(value) || value.includes('\r')) throw new Refusal('bad_request', 'description');
  if (Array.from(value.trim()).length < REPORT.descriptionMinChars) throw new Refusal('bad_request', 'description too short');
  if (Array.from(value).length > REPORT.descriptionChars) throw new Refusal('too_large', 'description');
  return value;
}

function logText(msg) {
  const value = msg.log_text;
  if (typeof value !== 'string') throw new Refusal('bad_request', 'log_text');
  if (utf8Bytes(value) > REPORT.logBytes) throw new Refusal('too_large', 'log_text');
  if (HAS_FORBIDDEN.test(value) || value.includes('\r')) throw new Refusal('bad_request', 'log_text');
  if (!value.trim()) throw new Refusal('bad_request', 'empty log');
  return value;
}

function yesNo(msg, field) {
  if (msg[field] !== 'yes' && msg[field] !== 'no') throw new Refusal('bad_request', field);
  return msg[field];
}

const meta = (field, options) => (msg) => text(msg, field, REPORT.metadataChars, options);

export const READERS = {
  description,
  launcher_version: meta('launcher_version', { pattern: VERSION }),
  game_build: meta('game_build'),
  title_id: meta('title_id', { optional: true, pattern: TITLE_ID }),
  media_id: meta('media_id', { optional: true, pattern: MEDIA_ID }),
  runtime: meta('runtime', { optional: true }),
  operating_system: meta('operating_system'),
  log_file: meta('log_file', { pattern: LOG_FILE }),
  log_clipped: (msg) => yesNo(msg, 'log_clipped'),
  log_text: logText,
};

// The announced crash dump of a report, or null for a report without one. Its name must be the selected log's.
function readDump(msg, logFile) {
  const named = Object.hasOwn(msg, 'dump_file');
  const sized = Object.hasOwn(msg, 'dump_bytes');
  if (!named && !sized) return null;
  if (!named || !sized) throw new Refusal('bad_request', 'dump_file and dump_bytes go together');
  if (!dumpNameMatches(logFile, msg.dump_file)) throw new Refusal('bad_request', 'dump_file');
  const bytes = msg.dump_bytes;
  if (!Number.isInteger(bytes) || bytes < REPORT.dumpMinBytes) throw new Refusal('bad_request', 'dump_bytes');
  if (bytes > REPORT.dumpBytes) throw new Refusal('too_large', 'dump_bytes');
  return { file: msg.dump_file, bytes };
}

// The stored fields of a request, or { code, detail } for the answer. Nothing here trusts a size the client states, and
// a field the page could not have shown is refused rather than dropped.
export function readReport(body) {
  if (body === null || typeof body !== 'object' || Array.isArray(body)) return { code: 'bad_request', detail: 'body' };
  for (const key of Object.keys(body)) {
    if (!ENVELOPE.has(key) && !DUMP_KEYS.has(key) && !IDEMPOTENCY.has(key) && !Object.hasOwn(READERS, key)) return { code: 'bad_request', detail: key };
  }
  try {
    const report = {};
    for (const [field, read] of Object.entries(READERS)) report[field] = read(body);
    for (const field of ['client_key', 'receipt']) {
      if (body[field] === undefined) {
        report[field] = '';
      } else if (typeof body[field] === 'string' && RECEIPT.test(body[field])) {
        report[field] = body[field];
      } else {
        throw new Refusal('bad_request', field);
      }
    }
    return { report, dump: readDump(body, report.log_file) };
  } catch (error) {
    if (error instanceof Refusal) return { code: error.code, detail: error.message };
    throw error;
  }
}

// One report's receipt from a lookup, or null. Nothing here says whether the report exists.
export function readClaim(entry) {
  if (entry === null || typeof entry !== 'object' || Array.isArray(entry)) return null;
  const { ticket, receipt } = entry;
  return isTicket(ticket) && typeof receipt === 'string' && RECEIPT.test(receipt) ? { ticket, receipt } : null;
}

export function readReadClaim(body) {
  if (body === null || typeof body !== 'object' || Object.keys(body).some((key) => key !== 'ticket' && key !== 'receipt')) return null;
  return readClaim(body);
}

// The claims of a status request, or null when it is malformed or too long.
export function readClaims(body) {
  if (body === null || typeof body !== 'object' || Object.keys(body).some((key) => key !== 'reports')) return null;
  const { reports } = body;
  if (!Array.isArray(reports) || reports.length > REPORT.statusBatch) return null;
  const claims = reports.map(readClaim);
  return claims.includes(null) ? null : claims;
}

// An admin's change: { change } or { detail }. A fixed version exists only on a Fixed report, so a stale one never shows.
export function readStatusChange(body) {
  if (body === null || typeof body !== 'object' || Array.isArray(body)) return { detail: 'body' };
  for (const key of Object.keys(body)) if (!STATUS_FIELDS.has(key)) return { detail: key };
  const { status, fixed_version: version = '', player_message: message = '' } = body;
  if (!REPORT_STATUSES.includes(status)) return { detail: 'status' };
  if (typeof version !== 'string' || (status === 'fixed' && version && !VERSION.test(version))) return { detail: 'fixed_version' };
  if (typeof message !== 'string' || HAS_FORBIDDEN.test(message) || message.includes('\r')) return { detail: 'player_message' };
  if (Array.from(message).length > REPORT.messageChars) return { detail: 'player_message' };
  return { change: { status, fixed_version: status === 'fixed' ? version : '', player_message: message.trim() } };
}

// { feedback } or { detail }. The revision is checked against the open request by ReportDesk.answer.
export function readFeedback(msg) {
  if (msg === null || typeof msg !== 'object' || Array.isArray(msg)) return { detail: 'body' };
  if (Object.keys(msg).some((key) => !ENVELOPE.has(key) && !FEEDBACK_FIELDS.has(key))) return { detail: 'fields' };
  const claim = readClaim(msg);
  if (!claim) return { detail: 'receipt' };
  if (!Number.isSafeInteger(msg.revision) || msg.revision <= 0) return { detail: 'revision' };
  if (!TEST_RESULTS.includes(msg.result)) return { detail: 'result' };
  const launcher = msg.launcher_version ?? '';
  if (typeof launcher !== 'string' || (launcher && !VERSION.test(launcher))) return { detail: 'launcher_version' };
  const build = msg.game_build ?? '';
  if (typeof build !== 'string' || HAS_CONTROL.test(build) || build !== build.trim() || Array.from(build).length > REPORT.metadataChars) {
    return { detail: 'game_build' };
  }
  return { feedback: { claim, revision: msg.revision, result: msg.result, launcher_version: launcher, game_build: build } };
}

// '' when no test request is open, else pending, fixed or not_fixed.
const feedbackOf = (row) => {
  if (row.status !== AWAITING_TEST) return '';
  return row.feedback_revision === row.status_ms ? row.feedback : 'pending';
};

const feedbackDetails = (row) => {
  const answer = feedbackOf(row);
  if (answer !== 'fixed' && answer !== 'not_fixed') return {};
  return {
    player_feedback_at: row.feedback_ms,
    player_feedback_launcher_version: row.feedback_launcher_version,
    player_feedback_game_build: row.feedback_game_build,
  };
};

const statusOf = (row) => ({
  status: row.status,
  status_updated_at: row.status_ms,
  fixed_version: row.fixed_version,
  player_message: row.player_message,
  player_feedback: feedbackOf(row),
  ...feedbackDetails(row),
});

const LIST_COLUMNS = `reports.ticket AS ticket, ms, launcher_version, game_build, title_id, media_id, runtime, operating_system,
  log_file, log_clipped, substr(description, 1, ${REPORT.previewChars}) AS preview,
  COALESCE(t.status, 'new') AS status, COALESCE(t.status_ms, ms) AS status_updated_at,
  CASE WHEN t.status = '${AWAITING_TEST}' THEN CASE WHEN t.feedback_revision = t.status_ms THEN t.feedback ELSE 'pending' END
  ELSE '' END AS player_feedback,
  COALESCE((SELECT CASE complete WHEN 1 THEN 'stored' ELSE 'uploading' END FROM report_dumps d
    WHERE d.ticket = reports.ticket), 'none') AS dump_status`;

const FEEDBACK_COLUMNS = [
  ['feedback', `TEXT NOT NULL DEFAULT 'pending'`],
  ['feedback_revision', 'INTEGER NOT NULL DEFAULT 0'],
  ['feedback_ms', 'INTEGER NOT NULL DEFAULT 0'],
  ['feedback_launcher_version', `TEXT NOT NULL DEFAULT ''`],
  ['feedback_game_build', `TEXT NOT NULL DEFAULT ''`],
  ['client_key_hash', `TEXT NOT NULL DEFAULT ''`],
];

// The report store. `sql` is { all, get, run, transaction? } over a SQLite database.
export class ReportDesk {
  constructor(sql, salt) {
    this.sql = sql;
    this.salt = salt;
    sql.run(`CREATE TABLE IF NOT EXISTS reports (ticket TEXT PRIMARY KEY, ms INTEGER NOT NULL,
      launcher_version TEXT NOT NULL, game_build TEXT NOT NULL, title_id TEXT NOT NULL DEFAULT '', media_id TEXT NOT NULL DEFAULT '',
      runtime TEXT NOT NULL DEFAULT '', operating_system TEXT NOT NULL, description TEXT NOT NULL,
      log_file TEXT NOT NULL, log_clipped TEXT NOT NULL, log_text TEXT NOT NULL)`);
    sql.run('CREATE TABLE IF NOT EXISTS report_quota (address_key TEXT NOT NULL, ms INTEGER NOT NULL)');
    sql.run(`CREATE TABLE IF NOT EXISTS report_tracking (ticket TEXT PRIMARY KEY, receipt_hash TEXT NOT NULL,
      submitted_ms INTEGER NOT NULL, status TEXT NOT NULL, status_ms INTEGER NOT NULL, fixed_version TEXT NOT NULL,
      player_message TEXT NOT NULL)`);
    sql.run(`CREATE TABLE IF NOT EXISTS report_dumps (ticket TEXT PRIMARY KEY, file TEXT NOT NULL, bytes INTEGER NOT NULL,
      complete INTEGER NOT NULL, ms INTEGER NOT NULL)`);
    sql.run(`CREATE TABLE IF NOT EXISTS report_dump_chunks (ticket TEXT NOT NULL, pos INTEGER NOT NULL, data BLOB NOT NULL,
      PRIMARY KEY (ticket, pos))`);
    const have = new Set(sql.all('PRAGMA table_info(report_tracking)').map((c) => c.name));
    for (const [column, type] of FEEDBACK_COLUMNS) {
      if (!have.has(column)) sql.run(`ALTER TABLE report_tracking ADD COLUMN ${column} ${type}`);
    }
    const haveReports = new Set(sql.all('PRAGMA table_info(reports)').map((c) => c.name));
    for (const column of ['title_id', 'media_id', 'runtime']) {
      if (!haveReports.has(column)) sql.run(`ALTER TABLE reports ADD COLUMN ${column} TEXT NOT NULL DEFAULT ''`);
    }
  }

  key(kind, value) {
    return sha256Hex(`${this.salt}|${kind}|${value}`).slice(0, 32);
  }

  // The answer code that refuses a report now, or null. The windows roll: a report leaves them one hour and one day after
  // it was accepted. The shorter window comes first, because that is the one to wait for.
  refusal(address, now) {
    this.sql.run('DELETE FROM report_quota WHERE ms <= ?', now - DAY_MS);
    const key = this.key('address', address);
    const used = this.sql.get(`SELECT COUNT(*) AS everyone, COALESCE(SUM(address_key = ?), 0) AS address_day,
      COALESCE(SUM(address_key = ? AND ms > ?), 0) AS address_hour FROM report_quota`, key, key, now - HOUR_MS);
    if (used.address_hour >= REPORT.perAddressPerHour) return 'hourly_limit';
    if (used.address_day >= REPORT.perAddressPerDay) return 'daily_limit';
    if (used.everyone >= REPORT.perDay) return 'limit';
    return null;
  }

  file(report, ticket, address, now, dump = null) {
    this.sql.run(`INSERT INTO reports (ticket, ms, launcher_version, game_build, title_id, media_id, runtime,
      operating_system, description, log_file, log_clipped, log_text)
      VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)`, ticket, now, report.launcher_version, report.game_build,
    report.title_id ?? '', report.media_id ?? '', report.runtime ?? '', report.operating_system, report.description,
    report.log_file, report.log_clipped, report.log_text);
    this.sql.run('INSERT INTO report_quota (address_key, ms) VALUES (?, ?)', this.key('address', address), now);
    this.sql.run(`DELETE FROM reports WHERE rowid IN
      (SELECT rowid FROM reports ORDER BY ms DESC, rowid DESC LIMIT -1 OFFSET ?)`, REPORT.kept);
    if (dump) this.sql.run('INSERT INTO report_dumps (ticket, file, bytes, complete, ms) VALUES (?, ?, ?, 0, ?)', ticket, dump.file, dump.bytes, now);
    this.trimDumps(now);
  }

  // A dump lives with its report, only the newest ones are kept, and an upload nobody finished does not stay for ever.
  trimDumps(now) {
    this.sql.run('DELETE FROM report_dumps WHERE complete = 0 AND ms <= ?', now - REPORT.dumpPendingMs);
    this.sql.run('DELETE FROM report_dumps WHERE ticket NOT IN (SELECT ticket FROM reports)');
    this.sql.run(`DELETE FROM report_dumps WHERE rowid IN
      (SELECT rowid FROM report_dumps ORDER BY ms DESC, rowid DESC LIMIT -1 OFFSET ?)`, REPORT.dumpsKept);
    this.sql.run('DELETE FROM report_dump_chunks WHERE ticket NOT IN (SELECT ticket FROM report_dumps)');
  }

  dump(ticket) {
    return this.sql.get('SELECT * FROM report_dumps WHERE ticket = ?', ticket) ?? null;
  }

  dumpStored(ticket) {
    return this.sql.get('SELECT COALESCE(MAX(pos + LENGTH(data)), 0) AS n FROM report_dump_chunks WHERE ticket = ?', ticket).n;
  }

  // A chunk goes at the end of what is stored; a second writer to the same place fails on the key.
  appendDump(ticket, pos, bytes) {
    this.sql.run('INSERT INTO report_dump_chunks (ticket, pos, data) VALUES (?, ?, ?)', ticket, pos, bytes);
  }

  // False unless the announced number of bytes arrived and they begin like a minidump.
  completeDump(ticket) {
    const dump = this.dump(ticket);
    if (!dump) return false;
    if (dump.complete) return true;
    if (this.dumpStored(ticket) !== dump.bytes) return false;
    const first = this.sql.get('SELECT data FROM report_dump_chunks WHERE ticket = ? AND pos = 0', ticket);
    if (!first || !isMinidump(new Uint8Array(first.data))) return false;
    this.sql.run('UPDATE report_dumps SET complete = 1 WHERE ticket = ?', ticket);
    return true;
  }

  // The stored bytes of a finished upload, or null.
  dumpContent(ticket) {
    const dump = this.dump(ticket);
    if (!dump?.complete) return null;
    const out = new Uint8Array(dump.bytes);
    let at = 0;
    for (const chunk of this.sql.all('SELECT data FROM report_dump_chunks WHERE ticket = ? ORDER BY pos', ticket)) {
      const data = new Uint8Array(chunk.data);
      out.set(data, at);
      at += data.length;
    }
    return at === dump.bytes ? out : null;
  }

  dumpSummary(ticket) {
    const dump = this.dump(ticket);
    return { dump_status: dump ? (dump.complete ? 'stored' : 'uploading') : 'none', dump_file: dump?.file ?? '', dump_bytes: dump?.bytes ?? 0 };
  }

  receiptHash(receipt) {
    return sha256Hex(`${this.salt}|receipt|${receipt}`);
  }

  clientKeyHash(clientKey) {
    return sha256Hex(`${this.salt}|client_key|${clientKey}`);
  }

  // The ticket a client key already filed, or null. A resend with the same key returns that report unchanged.
  findByClientKey(clientKeyHash) {
    if (!clientKeyHash) return null;
    return this.sql.get('SELECT ticket FROM report_tracking WHERE client_key_hash = ?', clientKeyHash)?.ticket ?? null;
  }

  receiptMatches(ticket, receipt) {
    const stored = this.sql.get('SELECT receipt_hash FROM report_tracking WHERE ticket = ?', ticket)?.receipt_hash;
    return Boolean(stored) && digestsMatch(stored, this.receiptHash(receipt));
  }

  submittedMs(ticket) {
    return this.sql.get('SELECT submitted_ms FROM report_tracking WHERE ticket = ?', ticket)?.submitted_ms ?? 0;
  }

  // A status outlives the log it came with, so its table is not trimmed with the reports.
  track(ticket, receipt, now, clientKeyHash = '') {
    this.sql.run(`INSERT INTO report_tracking (ticket, receipt_hash, submitted_ms, status, status_ms, fixed_version, player_message, client_key_hash)
      VALUES (?, ?, ?, 'new', ?, '', '', ?)`, ticket, this.receiptHash(receipt), now, now, clientKeyHash);
    this.sql.run(`DELETE FROM report_tracking WHERE rowid IN
      (SELECT rowid FROM report_tracking ORDER BY submitted_ms DESC, rowid DESC LIMIT -1 OFFSET ?)`, REPORT.statusKept);
  }

  // Every claim costs the same hash, so a wrong receipt and an unknown ticket cannot be told apart. A report from before
  // receipts has an empty hash, which no digest matches.
  claimed({ ticket, receipt }) {
    const hash = this.receiptHash(receipt);
    const row = this.sql.get('SELECT * FROM report_tracking WHERE ticket = ?', ticket);
    return row && digestsMatch(row.receipt_hash, hash) ? row : null;
  }

  // What the launcher may know of the claimed reports; a claim that fails is left out.
  statuses(claims) {
    return claims.map((claim) => this.claimed(claim)).filter(Boolean).map((row) => ({
      ticket: row.ticket,
      status: row.status,
      status_updated_at: row.status_ms,
      ...(row.fixed_version ? { fixed_version: row.fixed_version } : {}),
      ...(row.player_message ? { player_message: row.player_message } : {}),
      ...this.testState(row),
    }));
  }

  testState(row) {
    if (row.status !== AWAITING_TEST) return {};
    const feedback = feedbackOf(row);
    return { test_feedback: feedback, ...(feedback === 'pending' ? {} : { test_feedback_at: row.feedback_ms }) };
  }

  // The first answer to a request is final: the same answer again changes nothing, another one is refused.
  answer({ claim, revision, result, launcher_version: launcher, game_build: build }, now) {
    const row = this.claimed(claim);
    if (!row) return { code: 'not_found' };
    if (row.status !== AWAITING_TEST || row.status_ms !== revision) return { code: 'stale_request' };
    const given = feedbackOf(row);
    if (given !== result) {
      if (given !== 'pending') return { code: 'already_answered' };
      this.sql.run(`UPDATE report_tracking SET feedback = ?, feedback_revision = ?, feedback_ms = ?, feedback_launcher_version = ?,
        feedback_game_build = ? WHERE ticket = ?`, result, revision, now, launcher, build, row.ticket);
    }
    const stored = this.sql.get('SELECT * FROM report_tracking WHERE ticket = ?', row.ticket);
    return { code: 'ok', state: { ticket: row.ticket, revision, ...this.testState(stored) } };
  }

  // The stored report for its owner, or null once its log is gone.
  report(claim) {
    const row = this.claimed(claim);
    const stored = row && this.get(row.ticket);
    if (!stored) return null;
    const { ms, ...report } = stored;
    return { ...report, ...this.dumpSummary(row.ticket), submitted_at: ms };
  }

  status(ticket) {
    const row = this.sql.get('SELECT * FROM report_tracking WHERE ticket = ?', ticket);
    if (row) return statusOf(row);
    const stored = this.sql.get('SELECT ms FROM reports WHERE ticket = ?', ticket);
    return stored ? { status: 'new', status_updated_at: stored.ms, fixed_version: '', player_message: '', player_feedback: '' } : null;
  }

  // The status after the change, or null for an unknown report. A save that changes nothing keeps its time.
  setStatus(ticket, change, now) {
    const current = this.status(ticket);
    if (!current) return null;
    if (Object.keys(change).every((field) => current[field] === change[field])) return current;
    const submitted = this.sql.get('SELECT ms FROM reports WHERE ticket = ?', ticket)?.ms ?? current.status_updated_at;
    // A test request is told apart by its time, so one saved in the same millisecond as the previous change still gets its own.
    const changedAt = change.status === AWAITING_TEST ? Math.max(now, current.status_updated_at + 1) : now;
    this.sql.run(`INSERT INTO report_tracking (ticket, receipt_hash, submitted_ms, status, status_ms, fixed_version, player_message)
      VALUES (?, '', ?, ?, ?, ?, ?) ON CONFLICT(ticket) DO UPDATE SET status = excluded.status, status_ms = excluded.status_ms,
      fixed_version = excluded.fixed_version, player_message = excluded.player_message`, ticket, submitted, change.status, changedAt,
    change.fixed_version, change.player_message);
    return this.status(ticket);
  }

  // The whole report and its log, and the status and receipt hash that let its owner look it up. False when nothing was
  // stored under the ticket.
  remove(ticket) {
    const atomically = this.sql.transaction ?? ((work) => work());
    return atomically(() => {
      const existed = this.taken(ticket);
      this.sql.run('DELETE FROM reports WHERE ticket = ?', ticket);
      this.sql.run('DELETE FROM report_tracking WHERE ticket = ?', ticket);
      this.sql.run('DELETE FROM report_dumps WHERE ticket = ?', ticket);
      this.sql.run('DELETE FROM report_dump_chunks WHERE ticket = ?', ticket);
      return existed;
    });
  }

  taken(ticket) {
    return Boolean(this.sql.get(`SELECT 1 AS x FROM reports WHERE ticket = ?
      UNION ALL SELECT 1 AS x FROM report_tracking WHERE ticket = ?`, ticket, ticket));
  }

  list(now) {
    this.trimDumps(now);
    return {
      reports: this.sql.all(`SELECT ${LIST_COLUMNS} FROM reports LEFT JOIN report_tracking t ON t.ticket = reports.ticket
        ORDER BY ms DESC, reports.rowid DESC`),
      kept: REPORT.kept,
    };
  }

  get(ticket) {
    return this.sql.get('SELECT * FROM reports WHERE ticket = ?', ticket) ?? null;
  }
}
