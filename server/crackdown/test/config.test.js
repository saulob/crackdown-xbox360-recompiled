import assert from 'node:assert/strict';
import { execFileSync } from 'node:child_process';
import { existsSync, mkdirSync, mkdtempSync, readdirSync, readFileSync, rmSync, writeFileSync } from 'node:fs';
import { tmpdir } from 'node:os';
import { join } from 'node:path';
import { fileURLToPath } from 'node:url';
import { test } from 'node:test';

import { ADMIN_TOKEN_NAME, EDGE_LIMITS } from '../src/admin.js';
import { SERVICE } from '../src/protocol.js';

const read = (path) => readFileSync(new URL(`../${path}`, import.meta.url), 'utf8').replace(/\r\n/g, '\n');
const CLASSES = [['LOBBY', 'CrackdownLobby'], ['MATCH', 'CrackdownMatch'], ['REPORTS', 'BugReportDesk']];

test('wrangler.toml deploys the one crackdown Worker with its three Durable Objects and no secret', () => {
  const toml = read('wrangler.toml');
  assert.match(toml, /^name = "crackdown"$/m);
  assert.equal(SERVICE, 'crackdown');
  assert.match(toml, /^main = "src\/worker\.js"$/m);
  assert.match(toml, /^workers_dev = true$/m);
  const worker = read('src/worker.js');
  for (const [binding, name] of CLASSES) {
    assert.match(toml, new RegExp(`name = "${binding}"\\nclass_name = "${name}"`));
    assert.match(worker, new RegExp(`^export class ${name} extends DurableObject`, 'm'));
  }
  assert.equal([...toml.matchAll(/^class_name = /gm)].length, CLASSES.length);
  assert.match(toml, /new_sqlite_classes = \["CrackdownLobby", "CrackdownMatch", "BugReportDesk"\]/);
  assert.doesNotMatch(toml, /\[vars\]|ADMIN_TOKEN|TOKEN\s*=|account_id/);
  assert.equal(ADMIN_TOKEN_NAME, 'CRACKDOWN_ADMIN_TOKEN');
});

test('each edge limiter has its own binding and namespace, with the limits the dashboard shows', () => {
  const toml = read('wrangler.toml');
  const limiters = [...toml.matchAll(/name = "(\w+)"\nnamespace_id = "(\d+)"\nsimple = \{ limit = (\d+), period = (\d+) \}/g)]
    .map(([, name, id, limit, period]) => ({ name, id, limit: Number(limit), period: Number(period) }));
  assert.deepEqual(limiters.map((l) => l.name), ['WS_UPGRADE_LIMITER', 'REPORT_LIMITER']);
  assert.equal(new Set(limiters.map((l) => l.id)).size, limiters.length);
  assert.ok(limiters.every((l) => l.id !== '0'));
  const shown = [EDGE_LIMITS.websocket, EDGE_LIMITS.reports];
  assert.deepEqual(limiters.map(({ limit, period }) => ({ limit, period })), shown);
});

test('package.json names the service and needs no dependency', () => {
  const pkg = JSON.parse(read('package.json'));
  assert.equal(pkg.name, 'crackdown');
  assert.equal(pkg.type, 'module');
  assert.equal(pkg.dependencies, undefined);
  assert.equal(pkg.devDependencies, undefined);
  assert.equal(pkg.scripts.test, 'node --test "test/*.test.js"');
});

test('no source or config names a retired Worker', () => {
  const sources = readdirSync(new URL('../src/', import.meta.url)).map((name) => `src/${name}`);
  for (const path of [...sources, 'wrangler.toml', 'package.json']) {
    assert.doesNotMatch(read(path), /crackdown-(bug-reports|lobby)\b|CRACKDOWN_(LOBBY|BUG_REPORT)_ADMIN_TOKEN/, path);
  }
});

test('no Worker source needs Node: Workers have no Buffer or node: modules without a compatibility flag', () => {
  for (const name of readdirSync(new URL('../src/', import.meta.url))) {
    assert.doesNotMatch(read(`src/${name}`), /\bBuffer\.|from 'node:|\bprocess\.|\brequire\(/, name);
  }
});

// The files of the repository under `folders` that exist now: tracked or new ones, never one the working tree deleted (a file
// removed on purpose stays in `ls-files --cached` until the removal is staged).
const sourceInventory = (repository, folders) => execFileSync('git', ['-C', repository, 'ls-files', '--cached', '--others', '--exclude-standard', '-z', '--', ...folders],
  { encoding: 'utf8', maxBuffer: 1 << 26 })
  .split('\0').filter((path) => path && existsSync(join(repository, path)));

test('the source inventory lists existing files only', () => {
  const repository = mkdtempSync(join(tmpdir(), 'crackdown-inventory-'));
  try {
    execFileSync('git', ['-C', repository, 'init', '-q'], { stdio: 'ignore' });
    mkdirSync(join(repository, 'src'));
    for (const name of ['kept.cpp', 'removed.cpp']) writeFileSync(join(repository, 'src', name), 'x\n');
    writeFileSync(join(repository, '.gitignore'), 'src/ignored.cpp\n');
    execFileSync('git', ['-C', repository, 'add', '--', 'src/kept.cpp', 'src/removed.cpp', '.gitignore'], { stdio: 'ignore' });
    rmSync(join(repository, 'src', 'removed.cpp'));
    writeFileSync(join(repository, 'src', 'new.cpp'), 'x\n');
    writeFileSync(join(repository, 'src', 'ignored.cpp'), 'x\n');
    assert.deepEqual(sourceInventory(repository, ['src']).sort(), ['src/kept.cpp', 'src/new.cpp']);
  } finally {
    rmSync(repository, { recursive: true, force: true });
  }
});

test('only the client\'s own ignore list names a retired Worker', () => {
  const repository = fileURLToPath(new URL('../../../', import.meta.url));
  const named = sourceInventory(repository, ['src', 'tools'])
    .filter((path) => /crackdown-(bug-reports|lobby)/.test(read(`../../${path}`)));
  assert.deepEqual(named, ['src/service_endpoints.h']);
});

test('bug reports and online telemetry stay logically separate', () => {
  for (const path of ['src/reports.js', 'src/report_api.js', 'src/report_service.js', 'src/report_limits.js']) {
    assert.doesNotMatch(read(path), /from '\.\/(hub|metrics|telemetry|room|abuse)\.js'/, path);
  }
  for (const path of ['src/hub.js', 'src/metrics.js', 'src/telemetry.js', 'src/room.js']) {
    assert.doesNotMatch(read(path), /from '\.\/report/, path);
  }
});
