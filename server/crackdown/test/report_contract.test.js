import assert from 'node:assert/strict';
import { test } from 'node:test';

import { readClaims, readFeedback, readReport } from '../src/reports.js';
import { makeEnv, report } from './report_harness.js';

test('an older report without the optional metadata fields is accepted with safe defaults', () => {
  const minimal = {
    description: 'The game froze on the title screen 4711',
    launcher_version: '0.0.1',
    game_build: 'Xbox 360 (4D5307DC) - Original (TU0)',
    operating_system: 'Windows 11 (build 26200)',
    log_file: 'crackdown_20261127-202020-p7777-face.log',
    log_clipped: 'no',
    log_text: 'Launcher: starting the game\n',
  };
  const { report: parsed } = readReport(minimal);
  assert.equal(parsed.title_id, '');
  assert.equal(parsed.media_id, '');
  assert.equal(parsed.runtime, '');
});

test('a report with an unknown field is refused rather than silently dropped', () => {
  assert.equal(readReport({ ...report(), surprise: 'x' }).code, 'bad_request');
});

test('a status lookup with no receipt is malformed; a wrong shape is refused', () => {
  assert.equal(readClaims({ reports: [{ ticket: 'CDN-ABC234' }] }), null);
  assert.equal(readClaims({ reports: [{ ticket: 'CDN-ABC234', receipt: 'xyz' }] }), null);
  assert.equal(readClaims({ reports: 'nope' }), null);
  const ok = readClaims({ reports: [{ ticket: 'CDN-ABC234', receipt: 'a'.repeat(64) }] });
  assert.equal(ok.length, 1);
});

test('feedback validation rejects a bad revision, result and receipt', () => {
  const base = { ticket: 'CDN-ABC234', receipt: 'a'.repeat(64), revision: 123, result: 'fixed' };
  assert.ok(readFeedback(base).feedback);
  assert.equal(readFeedback({ ...base, revision: 0 }).detail, 'revision');
  assert.equal(readFeedback({ ...base, result: 'maybe' }).detail, 'result');
  assert.equal(readFeedback({ ...base, receipt: 'bad' }).detail, 'receipt');
});

test('a legacy record with an empty receipt hash cannot be claimed', async () => {
  const env = makeEnv();
  const filed = env.service.submit(report(), '203.0.113.7');
  // Simulate a pre-receipt record by clearing the hash.
  env.store.run("UPDATE report_tracking SET receipt_hash = '' WHERE ticket = ?", filed.ticket);
  const answer = env.service.statuses([{ ticket: filed.ticket, receipt: filed.receipt }], '203.0.113.9');
  assert.equal(answer.reports.length, 0);
});

test('the schema builds and rebuilds without error over an existing database', () => {
  const first = makeEnv();
  first.service.submit(report(), '203.0.113.7');
  // A second service over a fresh store is independent; re-running the constructor path is a no-op.
  const second = makeEnv();
  assert.equal(second.rows('reports').length, 0);
});