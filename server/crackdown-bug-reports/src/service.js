// The report service behind the Durable Object: the store, the abuse limits and the random values. No Cloudflare import,
// so Node runs it in the tests. Every method answers { code: 'ok', ... } or { code } with what went wrong.
import { PROTECTION, RateLimiter } from './limits.js';
import { ReportDesk, readFeedback, ticketCode } from './reports.js';
import { toHex } from './sha256.js';

export const SERVICE = 'crackdown-bug-reports';
export const PROTOCOL = 1;
export const WORKER_BUILD = '2026-12-01-crackdown-bug-reports';

// host: { sql: { all, get, run, transaction? }, now(), randomBytes(n), log(text) }
export class ReportService {
  constructor(host) {
    this.host = host;
    this.desk = new ReportDesk(host.sql, this.salt());
    this.guards = {
      submitAll: new RateLimiter(PROTECTION.submitAll),
      submitAddress: new RateLimiter(PROTECTION.submitAddress),
      lookupAll: new RateLimiter(PROTECTION.lookupAll),
      statusAddress: new RateLimiter(PROTECTION.statusAddress),
      readAddress: new RateLimiter(PROTECTION.readAddress),
      dumpAddress: new RateLimiter(PROTECTION.dumpAddress),
    };
  }

  // The service's own random salt for the keys of the quota and the receipts; it never leaves the database.
  salt() {
    const { sql } = this.host;
    sql.run('CREATE TABLE IF NOT EXISTS meta (k TEXT PRIMARY KEY, v TEXT NOT NULL)');
    const stored = sql.get("SELECT v FROM meta WHERE k = 'salt'");
    if (stored) return stored.v;
    const salt = toHex(this.host.randomBytes(32));
    sql.run("INSERT INTO meta (k, v) VALUES ('salt', ?)", salt);
    return salt;
  }

  limited(guards) {
    const now = this.host.now();
    if (!guards.every(([guard, key]) => this.guards[guard].allows(key, now))) return true;
    for (const [guard, key] of guards) this.guards[guard].take(key, now);
    return false;
  }

  newTicket() {
    let ticket;
    do ticket = ticketCode(this.host.randomBytes(6));
    while (this.desk.taken(ticket));
    return ticket;
  }

  submit(report, address, dump = null) {
    if (this.limited([['submitAll', 'all'], ['submitAddress', address]])) return { code: 'limit' };
    const now = this.host.now();
    // A client that names a key and receipt it already holds gets its original report back, never a second one.
    if (report.client_key && report.receipt) {
      const keyHash = this.desk.clientKeyHash(report.client_key);
      const existing = this.desk.findByClientKey(keyHash);
      if (existing) {
        if (!this.desk.receiptMatches(existing, report.receipt)) return { code: 'bad_request', detail: 'receipt' };
        return { code: 'ok', ticket: existing, receipt: report.receipt, submitted_at: this.desk.submittedMs(existing),
          dump: this.desk.dumpSummary(existing).dump_status, duplicate: true };
      }
    }
    const atomically = this.host.sql.transaction ?? ((work) => work());
    const filed = atomically(() => {
      const refusal = this.desk.refusal(address, now);
      if (refusal) return { code: refusal };
      const ticket = this.newTicket();
      const receipt = report.receipt || toHex(this.host.randomBytes(32));
      const keyHash = report.client_key ? this.desk.clientKeyHash(report.client_key) : '';
      this.desk.file(report, ticket, address, now, dump);
      this.desk.track(ticket, receipt, now, keyHash);
      return { code: 'ok', ticket, receipt, submitted_at: now, dump: dump ? 'expected' : 'none' };
    });
    if (filed.code !== 'ok') this.host.log(`report refused: ${filed.code}`);
    return filed;
  }

  statuses(claims, address) {
    if (this.limited([['lookupAll', 'all'], ['statusAddress', address]])) return { code: 'limit' };
    return { code: 'ok', reports: this.desk.statuses(claims) };
  }

  read(claim, address) {
    if (this.limited([['lookupAll', 'all'], ['readAddress', address]])) return { code: 'limit' };
    const report = this.desk.report(claim);
    return report ? { code: 'ok', report } : { code: 'not_found' };
  }

  feedback(message, address) {
    if (this.limited([['lookupAll', 'all'], ['statusAddress', address]])) return { code: 'limit' };
    const { feedback, detail } = readFeedback(message);
    if (!feedback) return { code: 'bad_request', detail };
    return this.desk.answer(feedback, this.host.now());
  }

  // Starts or resumes a crash dump upload: the offset already stored, the announced total and whether it is complete.
  dumpStart(claim, address) {
    if (this.limited([['lookupAll', 'all'], ['dumpAddress', address]])) return { code: 'limit' };
    if (!this.desk.claimed(claim)) return { code: 'not_found' };
    const summary = this.desk.dumpSummary(claim.ticket);
    if (summary.dump_status === 'none') return { code: 'bad_request', detail: 'no dump announced' };
    return { code: 'ok', stored: this.desk.dumpStored(claim.ticket), bytes: summary.dump_bytes, complete: summary.dump_status === 'stored' };
  }

  // Appends one chunk at `offset`; a second writer to the same place fails on the key, so a retry is idempotent.
  dumpChunk(claim, offset, bytes, address) {
    if (this.limited([['lookupAll', 'all'], ['dumpAddress', address]])) return { code: 'limit' };
    if (!this.desk.claimed(claim)) return { code: 'not_found' };
    const dump = this.desk.dump(claim.ticket);
    if (!dump || dump.complete) return { code: 'bad_request', detail: 'no open upload' };
    if (!Number.isSafeInteger(offset) || offset !== this.desk.dumpStored(claim.ticket)) return { code: 'bad_request', detail: 'offset' };
    if (bytes.length === 0 || bytes.length > 64 * 1024 || offset + bytes.length > dump.bytes) return { code: 'bad_request', detail: 'chunk' };
    try {
      this.desk.appendDump(claim.ticket, offset, bytes);
    } catch {
      return { code: 'ok', stored: this.desk.dumpStored(claim.ticket), duplicate: true };
    }
    return { code: 'ok', stored: this.desk.dumpStored(claim.ticket) };
  }

  dumpEnd(claim, address) {
    if (this.limited([['lookupAll', 'all'], ['dumpAddress', address]])) return { code: 'limit' };
    if (!this.desk.claimed(claim)) return { code: 'not_found' };
    if (!this.desk.completeDump(claim.ticket)) return { code: 'dump_incomplete', stored: this.desk.dumpStored(claim.ticket) };
    return { code: 'ok', complete: true, bytes: this.desk.dump(claim.ticket).bytes };
  }

  dumpContent(ticket) {
    return this.desk.dumpContent(ticket);
  }

  list() {
    return this.desk.list(this.host.now());
  }

  get(ticket) {
    const found = this.desk.get(ticket);
    return found ? { ...found, ...this.desk.status(ticket), ...this.desk.dumpSummary(ticket) } : null;
  }

  setStatus(ticket, change) {
    return this.desk.setStatus(ticket, change, this.host.now());
  }

  remove(ticket) {
    return this.desk.remove(ticket);
  }
}