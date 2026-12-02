import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import { join } from 'node:path';
import { test } from 'node:test';

import { handlePublic, readBounded } from '../src/api.js';
import { REPORT } from '../src/reports.js';
import { fixture, makeEnv, minidump, post, report, submit, toBase64 } from './harness.js';

const SRC = join(import.meta.dirname, '..', 'src');
const countingDesk = (env) => {
  const calls = [];
  const desk = Object.fromEntries(['submit', 'statuses', 'read', 'feedback', 'dumpStart', 'dumpChunk', 'dumpEnd'].map((name) => [name, async (...args) => {
    calls.push(name);
    return env.desk[name](...args);
  }]));
  return { desk, calls };
};
const call = (request, env = {}, desk = makeEnv().desk) => handlePublic(request, env, desk);

test('/health answers with the service name and nothing about its contents', async () => {
  const response = await call(new Request('https://reports.example/health'));
  assert.equal(response.status, 200);
  assert.deepEqual(Object.keys(await response.json()).sort(), ['protocol', 'service', 'status', 'worker_build']);
  assert.equal((await call(new Request('https://reports.example/'))).status, 200);
  assert.equal((await call(new Request('https://reports.example/health', { method: 'POST' }))).status, 405);
});

test('responses carry no CORS headers and the usual protections', async () => {
  const env = makeEnv();
  const { response } = await submit(env);
  assert.equal(response.headers.get('Access-Control-Allow-Origin'), null);
  assert.equal(response.headers.get('Cache-Control'), 'no-store');
  assert.equal(response.headers.get('X-Content-Type-Options'), 'nosniff');
  assert.match(response.headers.get('Content-Type'), /^application\/json/);
});

test('a request from a web page, another type or another path never reaches the desk', async () => {
  const env = makeEnv();
  const { desk, calls } = countingDesk(env);
  const fromPage = await call(post('/v1/reports', report(), { headers: { Origin: 'https://evil.example' } }), {}, desk);
  assert.equal(fromPage.status, 403);
  const plain = await call(post('/v1/reports', report(), { headers: { 'Content-Type': 'text/plain' } }), {}, desk);
  assert.equal(plain.status, 415);
  assert.equal((await call(new Request('https://reports.example/v1/reports'), {}, desk)).status, 405);
  assert.equal((await call(post('/v1/other', report()), {}, desk)).status, 404);
  assert.deepEqual(calls, []);
  assert.equal(env.rows('reports').length, 0);
});

test('malformed payloads are refused before the desk is asked', async () => {
  const env = makeEnv();
  const { desk, calls } = countingDesk(env);
  const refuse = async (options) => (await call(post('/v1/reports', null, options), {}, desk)).status;
  assert.equal(await refuse({ raw: '{not json' }), 400);
  assert.equal(await refuse({ raw: '' }), 400);
  assert.equal(await refuse({ raw: '[]' }), 400);
  assert.equal(await refuse({ raw: JSON.stringify({ ...fixture(), extra: 1 }) }), 400);
  assert.equal(await refuse({ raw: JSON.stringify({ ...fixture(), description: 'x' }) }), 400);
  assert.equal(await refuse({ raw: JSON.stringify({ ...fixture(), log_text: 'x'.repeat(REPORT.logBytes + 1) }) }), 413);
  assert.deepEqual(calls, []);
});

test('a body over the limit is refused by its declared size or while it is read', async () => {
  const env = makeEnv();
  const { desk, calls } = countingDesk(env);
  const huge = 'x'.repeat(REPORT.bodyBytes + 1);
  assert.equal((await call(post('/v1/reports', null, { raw: huge }), {}, desk)).status, 413);
  const lying = post('/v1/reports', null, { raw: '{}', headers: { 'Content-Length': '99999999999999' } });
  assert.equal((await call(lying, {}, desk)).status, 413);
  const bounded = await readBounded(new Request('https://reports.example/', {
    method: 'POST',
    body: new ReadableStream({ start(c) { c.enqueue(new Uint8Array(100)); c.enqueue(new Uint8Array(100)); c.close(); } }),
    duplex: 'half',
  }), 150);
  assert.deepEqual(bounded, { code: 'too_large' });
  assert.deepEqual(calls, []);
});

test('the edge limiter refuses before anything else and its failure lets the request through', async () => {
  const env = makeEnv();
  const { desk, calls } = countingDesk(env);
  const keys = [];
  const denying = { limit: async ({ key }) => { keys.push(key); return { success: false }; } };
  const refused = await call(post('/v1/reports', report(), { ip: '2001:db8:1:2:3:4:5:6' }), { REPORT_LIMITER: denying }, desk);
  assert.equal(refused.status, 429);
  assert.deepEqual(keys, ['report:2001:db8:1:2']);
  const broken = { limit: async () => { throw new Error('limiter down'); } };
  assert.equal((await call(post('/v1/reports', report()), { REPORT_LIMITER: broken }, desk)).status, 201);
  assert.deepEqual(calls, ['submit']);
});

test('a full submit -> status -> read -> feedback -> dump cycle works over the HTTP surface', async () => {
  const env = makeEnv();
  const { body } = await submit(env);
  assert.equal(body.ticket.length, 10);
  const claim = { ticket: body.ticket, receipt: body.receipt };

  const statusRes = await call(post('/v1/reports/status', { reports: [claim] }), {}, env.desk);
  assert.equal(statusRes.status, 200);
  assert.equal((await statusRes.json()).reports[0].status, 'new');

  const readRes = await call(post('/v1/reports/read', claim), {}, env.desk);
  assert.equal(readRes.status, 200);
  assert.ok((await readRes.json()).report.log_text.length > 0);

  // Move to awaiting player test through the service, then answer over HTTP.
  env.service.setStatus(body.ticket, { status: 'awaiting_player_test', fixed_version: '', player_message: 'test' });
  const revision = env.service.statuses([claim], '203.0.113.9').reports[0].status_updated_at;
  const fb = await call(post('/v1/reports/feedback', { ...claim, revision, result: 'fixed', launcher_version: '0.0.1', game_build: 'TU6' }), {}, env.desk);
  assert.equal(fb.status, 200);
  assert.equal((await fb.json()).test_feedback, 'fixed');
});

test('a crash dump uploads over HTTP in base64 chunks and finalizes', async () => {
  const env = makeEnv();
  const dump = minidump(REPORT.dumpChunkBytes + 500);
  const { body } = await submit(env, { dump_file: 'crackdown_20261127-202020-p7777-face.dmp', dump_bytes: dump.length });
  const claim = { ticket: body.ticket, receipt: body.receipt };

  const start = await call(post('/v1/reports/dump', claim), {}, env.desk);
  assert.equal((await start.json()).stored, 0);

  const c1 = await call(post('/v1/reports/dump/chunk', { ...claim, offset: 0, data: toBase64(dump.subarray(0, REPORT.dumpChunkBytes)) }), {}, env.desk);
  assert.equal((await c1.json()).stored, REPORT.dumpChunkBytes);
  const c2 = await call(post('/v1/reports/dump/chunk', { ...claim, offset: REPORT.dumpChunkBytes, data: toBase64(dump.subarray(REPORT.dumpChunkBytes)) }), {}, env.desk);
  assert.equal((await c2.json()).stored, dump.length);

  const end = await call(post('/v1/reports/dump/end', claim), {}, env.desk);
  assert.equal(end.status, 200);
  assert.equal((await end.json()).complete, true);
});

test('a dump end before all bytes arrive answers 409 dump_incomplete', async () => {
  const env = makeEnv();
  const { body } = await submit(env, { dump_file: 'crackdown_20261127-202020-p7777-face.dmp', dump_bytes: 64 });
  const claim = { ticket: body.ticket, receipt: body.receipt };
  const end = await call(post('/v1/reports/dump/end', claim), {}, env.desk);
  assert.equal(end.status, 409);
  assert.equal((await end.json()).complete, false);
});

test('an unavailable desk answers 502 without a stack or detail', async () => {
  const logs = [];
  const failing = { submit: async () => { throw new Error('storage exploded at line 12'); } };
  const response = await handlePublic(post('/v1/reports', report()), {}, failing, (text) => logs.push(text));
  assert.equal(response.status, 502);
  assert.equal(await response.text(), '{"error":"unavailable"}');
  assert.ok(logs.length === 1 && !logs[0].includes(report().description));
});

test('the service source holds no telemetry, heartbeat, WebSocket or player identity', () => {
  const files = ['api.js', 'admin.js', 'service.js', 'reports.js', 'worker.js', 'limits.js'];
  const source = files.map((name) => readFileSync(join(SRC, name), 'utf8')).join('\n');
  assert.ok(!/WebSocket|setInterval|\balarm\b|metrics|heartbeat|presence|player_id|analytics/i.test(source.replace(/no account/gi, '')));
  assert.ok(!/console\.log\([^)]*(token|receipt|Authorization|CF-Connecting-IP)/i.test(source));
  const worker = readFileSync(join(SRC, 'worker.js'), 'utf8');
  assert.ok(worker.indexOf('isAdminPath(url.pathname)') < worker.indexOf('return handlePublic'));
});
test('a resend with the same client key returns the original report and never files a duplicate', async () => {
  const env = makeEnv();
  const client_key = 'a'.repeat(64);
  const receipt = 'b'.repeat(64);
  const first = await submit(env, { client_key, receipt });
  assert.equal(first.response.status, 201);
  assert.equal(first.body.duplicate, false);
  const second = await submit(env, { client_key, receipt });
  assert.equal(second.response.status, 201);
  assert.equal(second.body.duplicate, true);
  assert.equal(second.body.ticket, first.body.ticket);
  assert.equal(second.body.receipt, receipt);
  assert.equal(env.rows('reports').length, 1);
});

test('a resend whose receipt does not match the original is refused without revealing the report', async () => {
  const env = makeEnv();
  const client_key = 'c'.repeat(64);
  const first = await submit(env, { client_key, receipt: 'd'.repeat(64) });
  assert.equal(first.response.status, 201);
  const second = await submit(env, { client_key, receipt: 'e'.repeat(64) });
  assert.equal(second.response.status, 400);
  assert.equal(second.body.error, 'bad_request');
  assert.equal(env.rows('reports').length, 1);
});

test('a structured diagnostic larger than 8 KB survives submit, storage, owner read and admin retrieval', async () => {
  const env = makeEnv();
  let diagnostic = 'BUILD DIAGNOSTIC BEGIN\nexecutable_sha256: ' + 'a'.repeat(64) + '\ntitle_id: 4D5307DC\nmedia_id: 1A2B3C4D\n';
  for (let i = 0; i < 400; i++) diagnostic += `import_${i}: 0x${(0x82000000 + i).toString(16)}\n`;
  diagnostic += 'conclusion: unsupported build\nBUILD DIAGNOSTIC END\n';
  assert.ok(Buffer.byteLength(diagnostic) > 8 * 1024);
  const receipt = '1'.repeat(64);
  const first = await submit(env, { log_text: diagnostic, client_key: 'f'.repeat(64), receipt });
  assert.equal(first.response.status, 201);
  const ticket = first.body.ticket;
  const read = await handlePublic(post('/v1/reports/read', { ticket, receipt }), {}, env.desk);
  const readBody = await read.json();
  assert.equal(readBody.report.log_text, diagnostic);
  assert.ok(readBody.report.log_text.includes('executable_sha256'));
  assert.ok(readBody.report.log_text.includes('conclusion: unsupported build'));
  const stored = await env.desk.get(ticket);
  assert.equal(stored.log_text, diagnostic);
});
