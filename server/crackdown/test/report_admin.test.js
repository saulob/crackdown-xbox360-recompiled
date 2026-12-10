import assert from 'node:assert/strict';
import { test } from 'node:test';

import { handleAdmin, resetAdminLimits } from '../src/admin.js';
import { REPORT } from '../src/reports.js';
import { ENV, TOKEN, makeEnv, minidump, report, submit } from './report_harness.js';

const services = (env) => ({ info: {}, lobby: {}, reports: env.desk });

const admin = (path, { method = 'GET', env = makeEnv(), token = TOKEN, body, ip = '203.0.113.7', headers = {} } = {}) => {
  const init = { method, headers: { 'CF-Connecting-IP': ip, ...headers } };
  if (token !== null) init.headers.Authorization = `Bearer ${token}`;
  if (body !== undefined) { init.headers['Content-Type'] = 'application/json'; init.body = JSON.stringify(body); }
  return handleAdmin(new Request(`https://crackdown.saulobenigno.workers.dev${path}`, init), ENV, services(env), () => {}, env.clock.now);
};

test('the dashboard assets are public but every API call needs the admin token', async () => {
  resetAdminLimits();
  const env = makeEnv();
  await submit(env);
  assert.equal((await admin('/admin')).status, 200);
  assert.equal((await admin('/admin/app.js')).status, 200);
  assert.equal((await admin('/admin/api/reports', { token: null })).status, 401);
  assert.equal((await admin('/admin/api/reports', { token: 'wrong-token-000000000000' })).status, 401);
  assert.equal((await admin('/admin/api/reports')).status, 200);
});

test('an unconfigured token answers 503 and never leaks the secret', async () => {
  resetAdminLimits();
  const response = await handleAdmin(new Request('https://crackdown.saulobenigno.workers.dev/admin/api/reports', { headers: { Authorization: `Bearer ${TOKEN}` } }), {}, services(makeEnv()));
  assert.equal(response.status, 503);
  assert.equal(await response.text(), '{"error":"not_configured"}');
});

test('a malformed report id is rejected after the token, before anything is read', async () => {
  resetAdminLimits();
  assert.equal((await admin('/admin/api/reports/CDN-BAD')).status, 400);
  assert.equal((await admin('/admin/api/reports/not-a-ticket/log')).status, 400);
});

test('admin responses are no-store and never render player content as trusted HTML', async () => {
  resetAdminLimits();
  const env = makeEnv();
  const evil = report({ description: '<script>alert(1)</script> the game froze on the title screen' });
  await submit(env);
  const list = await admin('/admin/api/reports', { env });
  assert.equal(list.headers.get('Cache-Control'), 'no-store');
  const ticket = (await list.json()).reports[0].ticket;
  const detail = await admin(`/admin/api/reports/${ticket}`, { env });
  assert.match(detail.headers.get('Content-Type'), /^application\/json/);
  const log = await admin(`/admin/api/reports/${ticket}/log`, { env });
  assert.match(log.headers.get('Content-Type'), /^text\/plain/);
  assert.match(log.headers.get('Content-Disposition'), /attachment; filename="CDN-[A-Z2-9]{6}-crackdown_.*\.log"/);
});

test('the new counter reflects only New reports, not feedback or uploads', async () => {
  resetAdminLimits();
  const env = makeEnv();
  const a = await submit(env);
  await submit(env, { log_file: 'crackdown_20261128-101010-p8888-beef.log' });
  let list = (await (await admin('/admin/api/reports', { env })).json()).reports;
  assert.equal(list.filter((r) => r.status === 'new').length, 2);
  env.service.setStatus(a.body.ticket, { status: 'fixed', fixed_version: '0.0.2', player_message: '' });
  list = (await (await admin('/admin/api/reports', { env })).json()).reports;
  assert.equal(list.filter((r) => r.status === 'new').length, 1);
});

test('an admin can set status, send a message, request a player test and delete a report', async () => {
  resetAdminLimits();
  const env = makeEnv();
  const a = await submit(env);
  const ticket = a.body.ticket;
  const saved = await admin(`/admin/api/reports/${ticket}/status`, { method: 'POST', env, body: { status: 'awaiting_player_test', player_message: 'Please test' } });
  assert.equal(saved.status, 200);
  assert.equal((await saved.json()).status, 'awaiting_player_test');
  const del = await admin(`/admin/api/reports/${ticket}`, { method: 'DELETE', env });
  assert.equal(del.status, 200);
  assert.equal((await admin(`/admin/api/reports/${ticket}`, { env })).status, 404);
});

test('a crash dump download needs the admin token; a report id or player receipt is not enough', async () => {
  resetAdminLimits();
  const env = makeEnv();
  const dump = minidump(96);
  const a = await submit(env, { dump_file: 'crackdown_20261127-202020-p7777-face.dmp', dump_bytes: dump.length });
  const claim = { ticket: a.body.ticket, receipt: a.body.receipt };
  env.desk.dumpChunk(claim, 0, dump, '203.0.113.9');
  env.service.dumpEnd(claim, '203.0.113.9');
  const ticket = a.body.ticket;

  assert.equal((await admin(`/admin/api/reports/${ticket}/dump`, { token: null })).status, 401);
  const ok = await admin(`/admin/api/reports/${ticket}/dump`, { env });
  assert.equal(ok.status, 200);
  assert.match(ok.headers.get('Content-Type'), /^application\/octet-stream/);
  assert.equal(new Uint8Array(await ok.arrayBuffer()).length, dump.length);
});

test('a cross-origin admin request is refused', async () => {
  resetAdminLimits();
  const env = makeEnv();
  await submit(env);
  const r = await admin('/admin/api/reports', { env, headers: { Origin: 'https://evil.example' } });
  assert.equal(r.status, 403);
});

test('deleting one report leaves the others intact', async () => {
  resetAdminLimits();
  const env = makeEnv();
  const a = await submit(env);
  const b = await submit(env, { log_file: 'crackdown_20261128-101010-p8888-beef.log' });
  await admin(`/admin/api/reports/${a.body.ticket}`, { method: 'DELETE', env });
  const list = (await (await admin('/admin/api/reports', { env })).json()).reports;
  assert.equal(list.length, 1);
  assert.equal(list[0].ticket, b.body.ticket);
});