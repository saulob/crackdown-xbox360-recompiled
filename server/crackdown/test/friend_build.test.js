import assert from 'node:assert/strict';
import { test } from 'node:test';

import { befriend, greeted, makeHub } from './harness.js';

const row = (client, other) => client.call('friends.list').friends.find((f) => f.player === other.who.player);
const lastStatus = (client) => client.events('friend.status').at(-1)?.friend;

test('a friend on another build is online, flagged incompatible, and cannot be invited', () => {
  const env = makeHub();
  const host = greeted(env, 1, { guest: 'base', build: 1 });
  const friend = greeted(env, 2, { guest: 'tu6', build: 1 });
  befriend(host, friend);
  host.call('party.create');

  const view = row(host, friend);
  assert.deepEqual([view.online, view.game_open, view.compatible, view.guest], [true, true, false, 'tu6']);
  env.clock.now += 60_000;
  assert.equal(host.call('invite.send', { player: friend.who.player }).code, 'version_mismatch');
  assert.equal(friend.events('invite').length, 0);
});

test('a friend who reconnects on a new build is reported at once, while the old connection is still open', () => {
  const env = makeHub();
  const watcher = greeted(env, 1, { guest: 'base', build: 1 });
  const first = greeted(env, 2, { guest: 'base', build: 1 });
  befriend(watcher, first);
  watcher.inbox = [];

  const reconnected = greeted(env, 2, { guest: 'tu6', build: 1 });
  const status = lastStatus(watcher);
  assert.ok(status, 'friends hear that the build changed');
  assert.deepEqual([status.guest, status.compatible], ['tu6', false]);
  assert.equal(row(watcher, reconnected).guest, 'tu6');

  first.drop();
  assert.equal(row(watcher, reconnected).guest, 'tu6');
  assert.equal(watcher.events('friend.status').length, 0, 'closing the old connection changes nothing a friend sees');
  assert.equal(watcher.events('friend.offline').length, 0);
});

test('a friend is reported on the build of the newest connection when the old one closes late', () => {
  const env = makeHub();
  const watcher = greeted(env, 1, { guest: 'tu6', build: 1 });
  const old = greeted(env, 2, { guest: 'base', build: 1 });
  befriend(watcher, old);
  const next = greeted(env, 2, { guest: 'tu6', build: 1 });
  watcher.inbox = [];
  assert.equal(row(watcher, next).guest, 'tu6', 'the newest connection speaks for the player');

  old.drop();
  assert.equal(row(watcher, next).compatible, true);
  assert.equal(row(watcher, next).guest, 'tu6');
  assert.ok(watcher.events('friend.offline').length === 0, 'the player is still online');
});

test('a build change back to the first build makes the pair compatible again', () => {
  const env = makeHub();
  const watcher = greeted(env, 1, { guest: 'base', build: 1 });
  const friend = greeted(env, 2, { guest: 'tu6', build: 1 });
  befriend(watcher, friend);
  assert.equal(row(watcher, friend).compatible, false);
  friend.drop();
  watcher.inbox = [];

  greeted(env, 2, { guest: 'base', build: 1 });
  const status = lastStatus(watcher);
  assert.deepEqual([status.online, status.compatible], [true, true]);
});

test('a hello that changes nothing a friend sees sends no extra status', () => {
  const env = makeHub();
  const watcher = greeted(env, 1);
  const friend = greeted(env, 2);
  befriend(watcher, friend);
  const second = greeted(env, 2);
  watcher.inbox = [];
  second.hello();
  assert.equal(watcher.events('friend.status').length, 0);
});

for (const guest of ['base', 'tu6']) {
  test(`two ${guest} players on the same build can invite each other`, () => {
    const env = makeHub();
    const host = greeted(env, 1, { guest, build: 1 });
    const friend = greeted(env, 2, { guest, build: 1 });
    befriend(host, friend);
    assert.equal(row(host, friend).compatible, true);
    host.call('party.create');
    env.clock.now += 60_000;
    assert.equal(host.call('invite.send', { player: friend.who.player }).code, 'ok');
    assert.equal(friend.events('invite').length, 1);
  });
}

test('the same guest on another build number is not compatible', () => {
  const env = makeHub();
  const host = greeted(env, 1, { guest: 'tu6', build: 1 });
  const friend = greeted(env, 2, { guest: 'tu6', build: 2 });
  befriend(host, friend);
  assert.equal(row(host, friend).compatible, false);
  host.call('party.create');
  env.clock.now += 60_000;
  assert.equal(host.call('invite.send', { player: friend.who.player }).code, 'version_mismatch');
});
