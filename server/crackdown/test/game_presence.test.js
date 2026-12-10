import assert from 'node:assert/strict';
import { test } from 'node:test';

import { befriend, greeted, makeHub } from './harness.js';

function refill(env) {
  env.clock.now += 60_000;
}

function friendRow(client, other) {
  return client.call('friends.list').friends.find((f) => f.player === other.who.player);
}

test('a friend with only the launcher open is online but is not offered an invitation', () => {
  const env = makeHub();
  const host = greeted(env, 1);
  const launcher = greeted(env, 2, { game: false });
  befriend(host, launcher);
  host.call('party.create');

  const row = friendRow(host, launcher);
  assert.deepEqual([row.online, row.state, row.game_open], [true, 'online', false]);
  assert.equal(host.call('invite.send', { player: launcher.who.player }).code, 'not_in_game');
  assert.equal(launcher.events('invite').length, 0);
});

test('a friend whose game is running can be invited, and friends hear the change', () => {
  const env = makeHub();
  const host = greeted(env, 1);
  const friend = greeted(env, 2, { game: false });
  befriend(host, friend);
  host.call('party.create');
  host.inbox = [];

  assert.equal(friend.call('presence.game', { open: true }).code, 'ok');
  const status = host.events('friend.status').at(-1);
  assert.deepEqual([status.friend.online, status.friend.game_open], [true, true]);
  refill(env);
  const sent = host.call('invite.send', { player: friend.who.player });
  assert.equal(sent.code, 'ok');
  assert.equal(friend.events('invite').length, 1);
});

test('a launcher cannot send or accept an invitation, only a running game can', () => {
  const env = makeHub();
  const host = greeted(env, 1);
  const guest = greeted(env, 2);
  befriend(host, guest);
  host.call('party.create');
  refill(env);
  const sent = host.call('invite.send', { player: guest.who.player });
  assert.equal(sent.code, 'ok');

  const launcherSecond = greeted(env, 2, { game: false });
  assert.equal(launcherSecond.call('invite.accept', { invite: sent.invite }).code, 'not_in_game');
  assert.equal(launcherSecond.events('invite').length, 0);

  const sender = greeted(env, 3, { game: false });
  assert.equal(sender.call('party.create').code, 'ok');
  assert.equal(sender.call('invite.send', { player: guest.who.player }).code, 'not_in_game');
  assert.equal(guest.call('invite.accept', { invite: sent.invite }).code, 'ok');
});

test('an invitation goes to the game socket of a player who also has a launcher socket', () => {
  const env = makeHub();
  const host = greeted(env, 1);
  const game = greeted(env, 2);
  const launcher = greeted(env, 2, { game: false });
  befriend(host, game);
  host.call('party.create');
  game.inbox = [];
  launcher.inbox = [];
  assert.equal(host.call('invite.send', { player: game.who.player }).code, 'ok');
  assert.equal(game.events('invite').length, 1);
  assert.equal(launcher.events('invite').length, 0);
});

test('closing the game before answering ends the invitation for both players', () => {
  const env = makeHub();
  const host = greeted(env, 1);
  const guest = greeted(env, 2);
  befriend(host, guest);
  host.call('party.create');
  refill(env);
  const sent = host.call('invite.send', { player: guest.who.player });
  host.inbox = [];
  guest.inbox = [];

  assert.equal(guest.call('presence.game', { open: false }).code, 'ok');
  const toHost = host.events('invite.ended');
  const toGuest = guest.events('invite.ended');
  assert.deepEqual(toHost.map((e) => [e.invite, e.reason]), [[sent.invite, 'game_closed']]);
  assert.deepEqual(toGuest.map((e) => [e.invite, e.reason]), [[sent.invite, 'game_closed']]);
  assert.equal(friendRow(host, guest).game_open, false);
  assert.equal(guest.call('presence.game', { open: true }).code, 'ok');
  assert.equal(guest.call('invite.accept', { invite: sent.invite }).code, 'not_found');
  const resent = host.call('invite.send', { player: guest.who.player });
  assert.equal(resent.code, 'ok');
});

test('another game socket of the same player keeps the invitation', () => {
  const env = makeHub();
  const host = greeted(env, 1);
  const first = greeted(env, 2);
  const second = greeted(env, 2);
  befriend(host, first);
  host.call('party.create');
  const sent = host.call('invite.send', { player: first.who.player });
  host.inbox = [];
  first.call('presence.game', { open: false });
  assert.equal(host.events('invite.ended').length, 0);
  assert.equal(second.call('invite.accept', { invite: sent.invite }).code, 'ok');
});

test('presence.game needs presence and a boolean, and repeating it changes nothing', () => {
  const env = makeHub();
  const player = greeted(env, 1);
  const friend = greeted(env, 2, { game: false });
  befriend(player, friend);
  friend.inbox = [];
  assert.equal(player.call('presence.game', { open: 'yes' }).code, 'bad_request');
  assert.equal(player.call('presence.game', {}).code, 'bad_request');
  assert.equal(player.call('presence.game', { open: true }).code, 'ok');
  assert.equal(friend.events('friend.status').length, 0);
  assert.equal(friend.call('presence.game', { open: false }).code, 'ok');
  friend.call('presence.game', { open: true });
  assert.equal(player.events('friend.status').length, 1);
  assert.equal(friend.call('presence.game', { open: true }).code, 'ok');
  assert.equal(player.events('friend.status').length, 0);

  const probe = env.connect(friend.who, { presence: false });
  assert.equal(probe.hello().code, 'ok');
  assert.equal(probe.call('presence.game', { open: true }).code, 'bad_request');
});

test('a player who disconnects is offline, not in the launcher', () => {
  const env = makeHub();
  const host = greeted(env, 1);
  const friend = greeted(env, 2);
  befriend(host, friend);
  friend.drop();
  const row = friendRow(host, friend);
  assert.deepEqual([row.online, row.state, row.game_open], [false, 'offline', undefined]);
});
