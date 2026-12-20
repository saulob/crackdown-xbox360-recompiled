import assert from 'node:assert/strict';
import { mkdtempSync, rmSync } from 'node:fs';
import { tmpdir } from 'node:os';
import { join } from 'node:path';
import { DatabaseSync } from 'node:sqlite';
import { test } from 'node:test';

import { LocalHost, sqliteStore } from '../local/host.js';
import { Hub, SCHEMA_VERSION } from '../src/hub.js';
import { befriend, greeted, identity, makeHub } from './harness.js';

function withFolder(run) {
  const folder = mkdtempSync(join(tmpdir(), 'crackdown-lobby-schema-'));
  try {
    return run(join(folder, 'lobby.sqlite'));
  } finally {
    rmSync(folder, { recursive: true, force: true });
  }
}

const columns = (db, table) => db.prepare(`PRAGMA table_info(${table})`).all().map((c) => c.name);
const tables = (db) => db.prepare("SELECT name FROM sqlite_master WHERE type = 'table'").all().map((t) => t.name);

test('a version 1 database gains the session and moderation storage without losing a row', () => withFolder((file) => {
  const first = makeHub({ db: file });
  const a = greeted(first, 1, { name: 'Alice' });
  const b = greeted(first, 2, { name: 'Bob' });
  befriend(a, b);
  a.call('pm.host', { slots: 2 });
  first.host.sql.close();

  const db = new DatabaseSync(file);
  db.exec(`DROP TABLE bans; DROP TABLE admin_audit;
    ALTER TABLE player_matches DROP COLUMN privacy; ALTER TABLE player_matches DROP COLUMN mode;
    ALTER TABLE player_matches DROP COLUMN requires; ALTER TABLE parties DROP COLUMN reached_full;
    DELETE FROM meta WHERE k = 'schema_version'`);
  assert.ok(!columns(db, 'player_matches').includes('privacy'));
  db.close();

  const upgraded = makeHub({ db: file });
  const stats = upgraded.hub.stats();
  assert.deepEqual([stats.players, stats.friendships, stats.parties], [2, 1, 1]);
  assert.equal(upgraded.hub.meta('schema_version'), String(SCHEMA_VERSION));
  const back = upgraded.connect(identity(1), { name: 'Alice' });
  assert.equal(back.hello().code, 'ok');
  assert.equal(back.call('friends.list').friends[0].player, identity(2).player);
  const again = back.call('pm.host', { slots: 2, privacy: 'public' });
  assert.equal(again.code, 'ok');
  assert.equal(upgraded.host.sql.get('SELECT privacy, mode, requires FROM player_matches').privacy, 'public');
  upgraded.host.sql.close();

  const check = new DatabaseSync(file);
  for (const name of ['bans', 'admin_audit']) assert.ok(tables(check).includes(name), name);
  assert.ok(columns(check, 'parties').includes('reached_full'));
  check.close();
}));

test('a deployed database with the retired block table and counter keeps working and keeps its rows', () => withFolder((file) => {
  const first = makeHub({ db: file });
  greeted(first, 1);
  greeted(first, 2);
  first.host.sql.close();
  const db = new DatabaseSync(file);
  db.exec(`CREATE TABLE blocks (player TEXT NOT NULL, blocked TEXT NOT NULL, since INTEGER NOT NULL,
      lobby INTEGER NOT NULL DEFAULT 0, PRIMARY KEY (player, blocked));
    INSERT INTO blocks VALUES ('${identity(1).player}', '${identity(2).player}', 1, 0);
    ALTER TABLE metrics_daily ADD COLUMN blocks INTEGER NOT NULL DEFAULT 0`);
  db.close();

  const env = makeHub({ db: file });
  const a = env.connect(identity(1));
  const b = env.connect(identity(2));
  assert.equal(a.hello().code, 'ok');
  assert.equal(b.hello().code, 'ok');
  befriend(a, b);
  assert.equal(a.call('friends.list').friends.length, 1);
  assert.equal(a.call('friends.block', { player: b.who.player }).code, 'bad_request');
  assert.ok(env.hub.metricsHistory(1));
  env.host.sql.close();

  const check = new DatabaseSync(file);
  assert.equal(check.prepare('SELECT COUNT(*) AS n FROM blocks').get().n, 1);
  check.close();
}));

test('a database written by a newer Worker is refused instead of being changed', () => withFolder((file) => {
  makeHub({ db: file }).host.sql.close();
  const db = new DatabaseSync(file);
  db.prepare("UPDATE meta SET v = ? WHERE k = 'schema_version'").run(String(SCHEMA_VERSION + 1));
  db.exec('DROP TABLE bans');
  db.close();
  const host = new LocalHost(sqliteStore(file));
  try {
    assert.throws(() => new Hub(host), /newer than this Worker/);
  } finally {
    host.sql.close();
  }
  const after = new DatabaseSync(file);
  assert.equal(after.prepare("SELECT v FROM meta WHERE k = 'schema_version'").get().v, String(SCHEMA_VERSION + 1));
  assert.ok(!tables(after).includes('bans'), 'a newer database was changed');
  after.close();
}));

test('bans and the audit trail persist across restarts; the audit keeps its newest rows only', () => withFolder((file) => {
  const env = makeHub({ db: file });
  env.host.sql.run('PRAGMA synchronous = OFF');
  const a = greeted(env, 1);
  env.hub.adminSetBanned(a.who.player, true);
  for (let i = 0; i < 510; i++) env.hub.audit('session_end', 'abcdef012345');
  env.host.sql.close();
  const again = makeHub({ db: file });
  assert.equal(again.connect(identity(1)).hello().code, 'banned');
  const { events } = again.hub.adminAudit();
  assert.equal(events.length, 500);
  assert.equal(again.host.sql.get('SELECT COUNT(*) AS n FROM admin_audit').n, 500);
  again.host.sql.close();
}));
