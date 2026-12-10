import assert from 'node:assert/strict';
import { test } from 'node:test';

import { LIMITS, MAX_PARTY } from '../src/protocol.js';
import { befriend, greeted, makeHub } from './harness.js';

const FRIEND_CODE = /[A-HJ-NP-Z2-9]{4}-[A-HJ-NP-Z2-9]{4}/;

function hosts(env) {
  const pub = greeted(env, 1, { name: 'Public' });
  const fri = greeted(env, 2, { name: 'Friends' });
  const pri = greeted(env, 3, { name: 'Private' });
  const viewer = greeted(env, 9, { name: 'Viewer' });
  const ids = {
    pub: pub.call('pm.host', { slots: 2, privacy: 'public', mode: 'free_for_all', qos: 'c0a80001' }).session,
    fri: fri.call('pm.host', { slots: 2, privacy: 'friends' }).session,
    pri: pri.call('pm.host', { slots: 2, privacy: 'private' }).session,
  };
  return { pub, fri, pri, viewer, ids };
}

test('a stranger sees only public sessions; a friend also sees friends-only ones, first; private ones need an invite', () => {
  const env = makeHub();
  const { fri, pri, viewer, ids } = hosts(env);
  assert.deepEqual(viewer.call('lobby.sessions').sessions.map((s) => s.session), [ids.pub]);
  befriend(fri, viewer);
  befriend(pri, viewer);
  assert.deepEqual(viewer.call('lobby.sessions').sessions.map((s) => s.session), [ids.fri, ids.pub]);
  assert.deepEqual(viewer.call('pm.search').sessions.map((s) => s.session), [ids.fri, ids.pub]);
  assert.equal(viewer.call('pm.join', { session: ids.pri }).code, 'not_found');
  pri.call('invite.send', { player: viewer.who.player });
  assert.equal(viewer.call('invite.accept', { invite: viewer.events('invite')[0].invite }).code, 'ok');
});

test('a public row carries the session, never an account, friend code, token, address or endpoint', () => {
  const env = makeHub();
  const { pub, viewer, ids } = hosts(env);
  const [row] = viewer.call('lobby.sessions').sessions;
  assert.deepEqual(Object.keys(row).sort(), ['age_ms', 'build', 'capacity', 'content', 'friend', 'guest', 'joinable', 'mode', 'name',
    'players', 'privacy', 'requires', 'session', 'transport']);
  assert.deepEqual([row.session, row.name, row.mode, row.privacy, row.players, row.capacity, row.joinable, row.friend],
    [ids.pub, 'Public', 'free_for_all', 'public', 1, 2, true, false]);
  const text = JSON.stringify(viewer.call('lobby.sessions'));
  assert.doesNotMatch(text, FRIEND_CODE);
  assert.ok(!text.includes(pub.who.player) && !text.includes(pub.who.token) && !text.includes('c0a80001'));
  assert.doesNotMatch(text, /\d+\.\d+\.\d+\.\d+|join_token|match/);
  const searched = viewer.call('pm.search').sessions.find((s) => s.session === ids.pub);
  assert.deepEqual([searched.player, searched.qos], ['', '']);
  assert.doesNotMatch(JSON.stringify(searched), FRIEND_CODE);
});

test('a stranger joins a public session without an invite; friends-only and private sessions answer not_found', () => {
  const env = makeHub();
  const { pub, viewer, ids } = hosts(env);
  const other = greeted(env, 10);
  assert.equal(other.call('pm.join', { session: ids.fri }).code, 'not_found');
  assert.equal(other.call('pm.join', { session: ids.pri }).code, 'not_found');
  const joined = viewer.call('pm.join', { session: ids.pub });
  assert.equal(joined.code, 'ok');
  assert.equal(joined.slot, 2);
  assert.match(joined.join_token, /^[0-9a-f]{32}$/);
  assert.deepEqual(pub.events('party.update').at(-1).party.members.map((m) => m.slot), [1, 2]);
  assert.equal(env.hub.metricsSummary().today.public_joins ?? env.hub.metricsHistory(1).totals.public_joins, 1);
});

test('a full public session stays listed but is not joinable, and a late joiner hears party_full', () => {
  const env = makeHub({ maxParty: null });
  const { viewer, ids } = hosts(env);
  assert.equal(viewer.call('pm.join', { session: ids.pub }).code, 'ok');
  const late = greeted(env, 11);
  const [row] = late.call('lobby.sessions').sessions;
  assert.deepEqual([row.players, row.capacity, row.joinable], [MAX_PARTY, MAX_PARTY, false]);
  assert.equal(late.call('pm.join', { session: ids.pub }).code, 'party_full');
  assert.deepEqual(late.call('pm.search').sessions, []);
});

test('a host that goes away takes the public session with it; a private session can turn public', () => {
  const env = makeHub();
  const { pub, pri, viewer, ids } = hosts(env);
  pub.drop();
  assert.deepEqual(viewer.call('lobby.sessions').sessions, []);
  assert.equal(pri.call('pm.host', { slots: 2, privacy: 'public' }).session, ids.pri);
  assert.deepEqual(viewer.call('lobby.sessions').sessions.map((s) => s.session), [ids.pri]);
  assert.equal(pri.call('pm.cancel').code, 'ok');
  assert.deepEqual(viewer.call('lobby.sessions').sessions, []);
});

test('the session list needs presence, is bounded and is rate limited with the search bucket', () => {
  const env = makeHub({ local: true });
  const probe = greeted(env, 1, { presence: false });
  assert.equal(probe.call('lobby.sessions').code, 'bad_request');
  for (let i = 0; i < LIMITS.lobbySessions + 5; i++) {
    assert.equal(greeted(env, 100 + i, { ip: '127.0.0.1' }).call('pm.host', { slots: 2, privacy: 'public' }).code, 'ok');
  }
  const viewer = greeted(env, 2);
  assert.equal(viewer.call('lobby.sessions').sessions.length, LIMITS.lobbySessions);
  let limited = 0;
  for (let i = 0; i < 100; i++) if (viewer.call('lobby.sessions').code === 'limit') limited += 1;
  assert.ok(limited > 0);
});

test('a host\'s session values reach every searcher, strangers included, and are bounded', () => {
  const env = makeHub();
  const host = greeted(env, 1, { name: 'Host' });
  const viewer = greeted(env, 9, { name: 'Viewer' });
  const values = '0000000900000002';
  const { session } = host.call('pm.host', { slots: 2, privacy: 'public', attributes: values });
  const find = () => viewer.call('pm.search').sessions.find((s) => s.session === session);
  assert.equal(find().attributes, values);
  assert.equal(find().qos, '');
  assert.equal(host.call('pm.host', { slots: 2, privacy: 'public', attributes: '0000000900000003' }).session, session);
  assert.equal(find().attributes, '0000000900000003');
  for (const bad of ['0', 'zz', 'AA', 'ab'.repeat(385), 7]) {
    assert.equal(host.call('pm.host', { slots: 2, privacy: 'public', attributes: bad }).code, 'bad_request');
  }
  assert.equal(find().attributes, '0000000900000003');
  assert.equal(host.call('pm.host', { slots: 2, privacy: 'public' }).session, session);
  assert.equal(find().attributes, '');
});
