import assert from 'node:assert/strict';
import fs from 'node:fs';

import { handlePublic } from '../src/api.js';
import { makeEnv } from './harness.js';

const payloadPath = process.argv[2];
assert.ok(payloadPath, 'missing payload path');
const rawBody = fs.readFileSync(payloadPath, 'utf8');
const sentPayload = JSON.parse(rawBody);
const env = makeEnv();

const post = (path, body) =>
  handlePublic(
    new Request(`https://crackdown-bug-reports.saulobenigno.workers.dev${path}`, {
      method: 'POST',
      headers: { 'Content-Type': 'application/json', 'CF-Connecting-IP': '198.51.100.42' },
      body: typeof body === 'string' ? body : JSON.stringify(body),
    }),
    {},
    env.desk
  );

// 1. Health check
const healthRes = await handlePublic(
  new Request('https://crackdown-bug-reports.saulobenigno.workers.dev/health', { method: 'GET' }),
  {},
  env.desk
);
assert.equal(healthRes.status, 200);
const health = await healthRes.json();
assert.equal(health.service, 'crackdown-bug-reports');
assert.equal(health.status, 'ok');

// 2. Submit exact C++ client JSON
const submitRes = await post('/v1/reports', rawBody);
assert.equal(submitRes.status, 201);
const submitted = await submitRes.json();
assert.ok(submitted.ticket && submitted.ticket.startsWith('CDN-'));
assert.equal(submitted.duplicate, false);

// 3. Idempotent retry with the exact same payload
const retryRes = await post('/v1/reports', rawBody);
assert.equal(retryRes.status, 201);
const retried = await retryRes.json();
assert.equal(retried.ticket, submitted.ticket);
assert.equal(retried.receipt, submitted.receipt);
assert.equal(retried.duplicate, true);

// 4. Status lookup
const statusRes = await post('/v1/reports/status', {
  reports: [{ ticket: submitted.ticket, receipt: submitted.receipt }],
});
assert.equal(statusRes.status, 200);
const statusBody = await statusRes.json();
assert.equal(statusBody.reports.length, 1);
assert.equal(statusBody.reports[0].ticket, submitted.ticket);
assert.equal(statusBody.reports[0].status, 'new');

// 5. Read back stored report
const readRes = await post('/v1/reports/read', {
  ticket: submitted.ticket,
  receipt: submitted.receipt,
});
assert.equal(readRes.status, 200);
const readBody = await readRes.json();
assert.equal(readBody.report.log_file, sentPayload.log_file);
assert.equal(readBody.report.title_id, '4D5307DC');

// 6. Resumable crash dump upload (synthetic 64-byte MDMP)
const dumpBytes = Buffer.alloc(64, 0x41);
dumpBytes.write('MDMP', 0, 'ascii');
const dumpStartRes = await post('/v1/reports/dump', {
  ticket: submitted.ticket,
  receipt: submitted.receipt,
});
assert.equal(dumpStartRes.status, 200);
const dumpStart = await dumpStartRes.json();
assert.equal(dumpStart.stored, 0);

const chunkRes = await post('/v1/reports/dump/chunk', {
  ticket: submitted.ticket,
  receipt: submitted.receipt,
  offset: 0,
  data: dumpBytes.toString('base64'),
});
assert.equal(chunkRes.status, 200);
assert.equal((await chunkRes.json()).stored, 64);

const endRes = await post('/v1/reports/dump/end', {
  ticket: submitted.ticket,
  receipt: submitted.receipt,
});
assert.equal(endRes.status, 200);
const ended = await endRes.json();
assert.equal(ended.complete, true);
assert.equal(ended.bytes, 64);
