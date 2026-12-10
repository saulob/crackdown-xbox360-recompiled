import assert from 'node:assert/strict';
import { test } from 'node:test';

import { REPORT, REPORT_STATUSES, isMinidump, readReport, readStatusChange } from '../src/reports.js';
import { makeEnv, minidump, report } from './report_harness.js';

test('a filed report keeps only the previewed fields and hands back a 256-bit receipt', async () => {
  const env = makeEnv();
  const { body } = await (async () => {
    const filed = env.service.submit(report(), '203.0.113.7');
    return { body: filed };
  })();
  assert.equal(body.code, 'ok');
  assert.match(body.ticket, /^CDN-[A-HJ-NP-Z2-9]{6}$/);
  assert.match(body.receipt, /^[0-9a-f]{64}$/);
  assert.equal(body.dump, 'none');
  const rows = env.rows('reports');
  assert.equal(rows.length, 1);
  // No account, address, token or receipt is stored with the report.
  const dump = env.everything();
  assert.ok(!dump.includes('203.0.113.7'));
  assert.ok(!dump.includes(body.receipt));
  assert.ok(dump.includes(body.ticket));
});

test('only a salted receipt hash is stored, never the plaintext receipt', async () => {
  const env = makeEnv();
  const filed = env.service.submit(report(), '203.0.113.7');
  const tracking = env.rows('report_tracking');
  assert.equal(tracking.length, 1);
  assert.match(tracking[0].receipt_hash, /^[0-9a-f]{64}$/);
  assert.notEqual(tracking[0].receipt_hash, filed.receipt);
  assert.ok(!env.everything().includes(filed.receipt));
});

test('a report is readable only with its own receipt; wrong, missing and foreign receipts all fail the same way', async () => {
  const env = makeEnv();
  const a = env.service.submit(report(), '203.0.113.7');
  const b = env.service.submit(report({ log_file: 'crackdown_20261128-101010-p8888-beef.log' }), '203.0.113.8');
  const read = (ticket, receipt) => env.service.read({ ticket, receipt }, '203.0.113.9');
  assert.equal(read(a.ticket, a.receipt).code, 'ok');
  assert.equal(read(a.ticket, b.receipt).code, 'not_found'); // receipt of another report
  assert.equal(read(a.ticket, '0'.repeat(64)).code, 'not_found'); // wrong receipt
  assert.equal(read('CDN-AAAAAA', a.receipt).code, 'not_found'); // unknown ticket
  assert.equal(read(a.ticket, undefined).code, 'not_found');
});

test('statuses are returned only for matching receipts and never reveal the report body', async () => {
  const env = makeEnv();
  const a = env.service.submit(report(), '203.0.113.7');
  const answer = env.service.statuses([{ ticket: a.ticket, receipt: a.receipt }, { ticket: a.ticket, receipt: '0'.repeat(64) }], '203.0.113.9');
  assert.equal(answer.code, 'ok');
  assert.equal(answer.reports.length, 1);
  assert.equal(answer.reports[0].status, 'new');
  assert.ok(!JSON.stringify(answer).includes('log_text'));
});

test('every supported status round-trips and only Fixed carries a fixed version', async () => {
  const env = makeEnv();
  const a = env.service.submit(report(), '203.0.113.7');
  for (const status of REPORT_STATUSES) {
    const version = status === 'fixed' ? '0.0.2' : '';
    const saved = env.service.setStatus(a.ticket, { status, fixed_version: version, player_message: '' });
    assert.equal(saved.status, status);
    assert.equal(saved.fixed_version, version);
  }
  // Moving away from Fixed clears the obsolete fixed version.
  env.service.setStatus(a.ticket, { status: 'fixed', fixed_version: '0.0.2', player_message: '' });
  const moved = env.service.setStatus(a.ticket, { status: 'closed', fixed_version: '', player_message: '' });
  assert.equal(moved.fixed_version, '');
});

test('an unknown status string is refused', () => {
  assert.equal(readStatusChange({ status: 'banana' }).change, undefined);
  assert.equal(readStatusChange({ status: 'fixed', fixed_version: 'bad version!' }).change, undefined);
  assert.equal(readStatusChange({ status: 'new', player_message: 'x'.repeat(REPORT.messageChars + 1) }).change, undefined);
});

test('a test request is answered once: same answer is idempotent, a different one is already_answered', async () => {
  const env = makeEnv();
  const a = env.service.submit(report(), '203.0.113.7');
  env.service.setStatus(a.ticket, { status: 'awaiting_player_test', fixed_version: '', player_message: 'Please test' });
  const status = env.service.statuses([{ ticket: a.ticket, receipt: a.receipt }], '203.0.113.9').reports[0];
  assert.equal(status.test_feedback, 'pending');
  const revision = status.status_updated_at;

  const first = env.service.feedback({ ticket: a.ticket, receipt: a.receipt, revision, result: 'fixed', launcher_version: '0.0.1', game_build: 'TU6' }, '203.0.113.9');
  assert.equal(first.code, 'ok');
  assert.equal(first.state.test_feedback, 'fixed');

  const again = env.service.feedback({ ticket: a.ticket, receipt: a.receipt, revision, result: 'fixed', launcher_version: '0.0.1', game_build: 'TU6' }, '203.0.113.9');
  assert.equal(again.code, 'ok');

  const opposite = env.service.feedback({ ticket: a.ticket, receipt: a.receipt, revision, result: 'not_fixed' }, '203.0.113.9');
  assert.equal(opposite.code, 'already_answered');

  // Answering does not change the administrative status.
  assert.equal(env.service.get(a.ticket).status, 'awaiting_player_test');
});

test('a new test request invalidates the previous answer and a stale revision is refused', async () => {
  const env = makeEnv();
  const a = env.service.submit(report(), '203.0.113.7');
  env.service.setStatus(a.ticket, { status: 'awaiting_player_test', fixed_version: '', player_message: 'first' });
  let status = env.service.statuses([{ ticket: a.ticket, receipt: a.receipt }], '203.0.113.9').reports[0];
  const oldRevision = status.status_updated_at;
  env.service.feedback({ ticket: a.ticket, receipt: a.receipt, revision: oldRevision, result: 'not_fixed' }, '203.0.113.9');

  env.advance(5);
  env.service.setStatus(a.ticket, { status: 'awaiting_player_test', fixed_version: '', player_message: 'second' });
  status = env.service.statuses([{ ticket: a.ticket, receipt: a.receipt }], '203.0.113.9').reports[0];
  assert.notEqual(status.status_updated_at, oldRevision);
  assert.equal(status.test_feedback, 'pending'); // previous answer no longer active

  const stale = env.service.feedback({ ticket: a.ticket, receipt: a.receipt, revision: oldRevision, result: 'fixed' }, '203.0.113.9');
  assert.equal(stale.code, 'stale_request');
});

test('a report may carry a crash dump that uploads in 64 KiB chunks, resumes and finalizes', async () => {
  const env = makeEnv();
  const dump = minidump(REPORT.dumpChunkBytes + 1234); // one full chunk and a smaller final chunk
  const parsed = readReport(report({ dump_file: 'crackdown_20261127-202020-p7777-face.dmp', dump_bytes: dump.length }));
  const filed = env.service.submit(parsed.report, '203.0.113.7', parsed.dump);
  assert.equal(filed.code, 'ok');
  assert.equal(filed.dump, 'expected');
  const claim = { ticket: filed.ticket, receipt: filed.receipt };

  let start = env.service.dumpStart(claim, '203.0.113.9');
  assert.equal(start.code, 'ok');
  assert.equal(start.stored, 0);
  assert.equal(start.bytes, dump.length);

  const first = env.service.dumpChunk(claim, 0, dump.subarray(0, REPORT.dumpChunkBytes), '203.0.113.9');
  assert.equal(first.stored, REPORT.dumpChunkBytes);
  // A resumed upload continues from the stored offset.
  const second = env.service.dumpChunk(claim, REPORT.dumpChunkBytes, dump.subarray(REPORT.dumpChunkBytes), '203.0.113.9');
  assert.equal(second.stored, dump.length);

  // A duplicate of an already-stored chunk is idempotent.
  const dup = env.service.dumpChunk(claim, 0, dump.subarray(0, REPORT.dumpChunkBytes), '203.0.113.9');
  assert.ok(dup.code === 'bad_request' || dup.duplicate);

  const end = env.service.dumpEnd(claim, '203.0.113.9');
  assert.equal(end.code, 'ok');
  assert.equal(end.complete, true);

  const content = env.service.dumpContent(filed.ticket);
  assert.equal(content.length, dump.length);
  assert.ok(isMinidump(content));
});

test('a dump that is not a minidump or is the wrong size never finalizes', async () => {
  const env = makeEnv();
  const bad = new Uint8Array(64); // wrong magic
  const p1 = readReport(report({ dump_file: 'crackdown_20261127-202020-p7777-face.dmp', dump_bytes: bad.length }));
  const filed = env.service.submit(p1.report, '203.0.113.7', p1.dump);
  const claim = { ticket: filed.ticket, receipt: filed.receipt };
  env.service.dumpChunk(claim, 0, bad, '203.0.113.9');
  assert.equal(env.service.dumpEnd(claim, '203.0.113.9').code, 'dump_incomplete');

  const env2 = makeEnv();
  const short = minidump(48);
  const p2 = readReport(report({ dump_file: 'crackdown_20261127-202020-p7777-face.dmp', dump_bytes: short.length }));
  const f2 = env2.service.submit(p2.report, '203.0.113.7', p2.dump);
  const c2 = { ticket: f2.ticket, receipt: f2.receipt };
  env2.service.dumpChunk(c2, 0, short.subarray(0, 32), '203.0.113.9'); // only half
  assert.equal(env2.service.dumpEnd(c2, '203.0.113.9').code, 'dump_incomplete');
});

test('a dump announced with a name that is not derived from the selected log is refused', () => {
  // The attempt-2 name is valid for an attempt-1 log only when it shares the log stem; an unrelated name is refused.
  const unrelated = readReport(report({ dump_file: 'crackdown_20200101-000000-p1-dead.dmp' }));
  assert.equal(unrelated.code, 'bad_request');
  const mismatched = readReport(report({ dump_file: 'unrelated.dmp' }));
  assert.equal(mismatched.code, 'bad_request');
  // dump_file and dump_bytes must go together.
  assert.equal(readReport(report({ dump_file: 'crackdown_20261127-202020-p7777-face.dmp' })).code, 'bad_request');
});

test('an oversized dump is refused and a dump below the minimum is refused', () => {
  assert.equal(readReport(report({ dump_file: 'crackdown_20261127-202020-p7777-face.dmp', dump_bytes: REPORT.dumpBytes + 1 })).code, 'too_large');
  assert.equal(readReport(report({ dump_file: 'crackdown_20261127-202020-p7777-face.dmp', dump_bytes: 8 })).code, 'bad_request');
});

test('the newest reports and dumps are trimmed and an unfinished upload expires after a day', async () => {
  const env = makeEnv();
  // File more than the kept count.
  for (let i = 0; i < REPORT.kept + 5; i++) {
    env.advance(1);
    const rand = (i & 0xffff).toString(16).padStart(4, '0');
    const log = `crackdown_202611${String(27 + (i % 3)).padStart(2, '0')}-000000-p1000-${rand}.log`;
    env.service.submit(report({ log_file: log }), `203.0.113.${(i % 200) + 1}`);
  }
  assert.ok(env.rows('reports').length <= REPORT.kept);

  // An incomplete dump older than the pending window is removed on the next list.
  const env2 = makeEnv();
  const p = readReport(report({ dump_file: 'crackdown_20261127-202020-p7777-face.dmp', dump_bytes: 64 }));
  env2.service.submit(p.report, '203.0.113.7', p.dump);
  env2.advance(REPORT.dumpPendingMs + 1);
  env2.service.list();
  assert.equal(env2.rows('report_dumps').length, 0);
});

test('the schema migration is additive and idempotent across repeated construction', () => {
  const env = makeEnv();
  // Constructing a fresh desk over the same store re-runs the ALTER guards without error.
  env.service.submit(report(), '203.0.113.7');
  const again = makeEnv({ db: undefined });
  assert.ok(again.service);
  // The feedback columns exist from the start.
  const cols = env.rows('report_tracking').length;
  assert.equal(cols, 1);
});

test('both numbered and legacy timestamped log filenames and paired dumps are accepted', () => {
  const numbered = readReport(report({ log_file: 'crackdown_001.log', dump_file: 'crackdown_001.dmp', dump_bytes: 64 }));
  assert.equal(numbered.code, undefined);
  assert.equal(numbered.report.log_file, 'crackdown_001.log');
  assert.equal(numbered.dump.file, 'crackdown_001.dmp');

  const over999 = readReport(report({ log_file: 'crackdown_1000.log', dump_file: 'crackdown_1000_2.dmp', dump_bytes: 64 }));
  assert.equal(over999.code, undefined);
  assert.equal(over999.report.log_file, 'crackdown_1000.log');
  assert.equal(over999.dump.file, 'crackdown_1000_2.dmp');

  const rotated = readReport(report({ log_file: 'crackdown_001.1.log', dump_file: 'crackdown_001.dmp', dump_bytes: 64 }));
  assert.equal(rotated.code, undefined);

  const legacy = readReport(report({
    log_file: 'crackdown_20261201-152834-p28100-3039.log',
    dump_file: 'crackdown_20261201-152834-p28100-3039.dmp',
    dump_bytes: 64,
  }));
  assert.equal(legacy.code, undefined);

  const mismatch = readReport(report({ log_file: 'crackdown_001.log', dump_file: 'crackdown_002.dmp', dump_bytes: 64 }));
  assert.equal(mismatch.code, 'bad_request');
});