import assert from 'node:assert/strict';
import { test } from 'node:test';

import { CONTENT, CONTENT_MASK, GAME_ID, GUESTS, PROTOCOL, canJoinSession, missingContent, parseSessionSettings } from '../src/protocol.js';
import { befriend, greeted, identity, makeHub } from './harness.js';

const ALL = CONTENT_MASK;

test('the identity is Crackdown: one game id, protocol 1, the base and Title Update 6 guests, four DLC bits', () => {
  assert.equal(GAME_ID, 'crackdown-recompiled-pc');
  assert.equal(PROTOCOL, 1);
  assert.deepEqual(GUESTS, ['base', 'tu6']);
  assert.deepEqual(CONTENT, { free_for_all: 1, four_play: 2, getting_busy: 4, keys_to_the_city: 8 });
  assert.equal(CONTENT_MASK, 0xf);
});

test('another game, another protocol and an unknown guest are three different refusals, counted apart', () => {
  const env = makeHub();
  const a = env.connect(identity(1));
  assert.equal(a.hello({ game: 'tmnt-reshelled-pc' }).code, 'other_game');
  assert.equal(a.hello({ game: 'tmnt-reshelled-pc', proto: 4 }).code, 'other_game');
  assert.equal(a.hello({ game: undefined }).code, 'other_game');
  assert.equal(a.hello({ proto: PROTOCOL + 1 }).code, 'proto');
  assert.equal(a.hello({ proto: String(PROTOCOL) }).code, 'proto');
  for (const guest of ['tu5', 'TU6', '', undefined, 6]) assert.equal(a.hello({ guest }).code, 'bad_guest', String(guest));
  for (const build of [-1, 0x10000, 1.5, '1', null]) assert.equal(a.hello({ build }).code, 'bad_request', String(build));
  for (const content of [-1, 0x100000000, 2.5, '1', true]) assert.equal(a.hello({ content }).code, 'bad_request', String(content));
  assert.equal(a.hello({ guest: 'tu6', build: 0xffff, content: 0xffffffff }).code, 'ok');
  const dims = env.hub.metrics.history(1).dimensions.reject;
  const count = (name) => dims.find((d) => d.value === name)?.count ?? 0;
  assert.ok(count('other_game') >= 1);
  assert.ok(count('lobby_protocol') >= 1);
});

test('content beyond the four known bits is dropped, so an unknown bit never decides a join', () => {
  const env = makeHub();
  const a = greeted(env, 1, { content: 0xfffffff0 + CONTENT.four_play });
  assert.equal(env.hub.adminPlayers().players.find((p) => p.player === a.who.player).content, CONTENT.four_play);
  assert.equal(missingContent({ content: 0 }, 0x30), 0);
  assert.equal(missingContent({ content: CONTENT.free_for_all }, CONTENT.free_for_all | CONTENT.getting_busy), CONTENT.getting_busy);
  assert.equal(missingContent(undefined, CONTENT.four_play), CONTENT.four_play);
  assert.equal(canJoinSession({ guest: 'base', build: 1, content: ALL }, { guest: 'base', build: 2, requires: 0 }), false);
  assert.equal(canJoinSession({ guest: 'base', build: 1, content: 0 }, { guest: 'base', build: 1 }), true);
});

test('session settings: privacy, mode and requires default and validate', () => {
  assert.deepEqual(parseSessionSettings({}), { privacy: 'friends', mode: 'campaign', requires: 0 });
  assert.deepEqual(parseSessionSettings({ privacy: 'public', mode: 'keys_to_the_city', requires: ALL }),
    { privacy: 'public', mode: 'keys_to_the_city', requires: ALL });
  for (const bad of [{ privacy: 'open' }, { mode: '' }, { mode: 'Campaign' }, { mode: 'x'.repeat(25) }, { mode: 'a b' },
    { requires: 16 }, { requires: -1 }, { requires: 1.5 }, { requires: '1' }]) {
    assert.throws(() => parseSessionSettings(bad), (e) => e.code === 'bad_request', JSON.stringify(bad));
  }
});

test('a different guest or build is refused for invites and joins, never shown as joinable', () => {
  const env = makeHub();
  const host = greeted(env, 1, { guest: 'tu6', build: 6 });
  const base = greeted(env, 2, { guest: 'base', build: 6 });
  const older = greeted(env, 3, { guest: 'tu6', build: 5 });
  const same = greeted(env, 4, { guest: 'tu6', build: 6 });
  for (const other of [base, older, same]) befriend(host, other);
  const session = host.call('pm.host', { slots: 2, privacy: 'public' }).session;
  for (const other of [base, older]) {
    assert.equal(host.call('invite.send', { player: other.who.player }).code, 'version_mismatch');
    assert.equal(other.call('pm.join', { session }).code, 'version_mismatch');
    assert.deepEqual(other.call('lobby.sessions').sessions, []);
    assert.deepEqual(other.call('pm.search').sessions, []);
  }
  assert.equal(same.call('pm.join', { session }).code, 'ok');
});

test('a session that requires DLC refuses a player without it; optional DLC the session does not require never refuses', () => {
  const env = makeHub();
  const host = greeted(env, 1, { content: ALL });
  const none = greeted(env, 2, { content: 0 });
  const some = greeted(env, 3, { content: CONTENT.keys_to_the_city });
  for (const other of [none, some]) befriend(host, other);
  const plain = host.call('pm.host', { slots: 2, privacy: 'friends', mode: 'campaign' });
  assert.equal(plain.code, 'ok');
  assert.equal(none.call('pm.join', { session: plain.session }).code, 'ok', 'the host owning DLC must not refuse a player without it');
  assert.equal(none.call('party.leave').code, 'ok');

  const keyed = host.call('pm.host', { slots: 2, privacy: 'friends', mode: 'keys_to_the_city', requires: CONTENT.keys_to_the_city });
  assert.equal(keyed.code, 'ok');
  const seen = none.call('lobby.sessions').sessions[0];
  assert.deepEqual([seen.requires, seen.missing, seen.joinable], [CONTENT.keys_to_the_city, CONTENT.keys_to_the_city, false]);
  assert.equal(none.call('pm.join', { session: keyed.session }).code, 'content_missing');
  assert.equal(host.call('invite.send', { player: none.who.player }).code, 'content_missing');
  assert.equal(some.call('pm.join', { session: keyed.session }).code, 'ok');

  const poor = greeted(env, 4, { content: 0 });
  assert.equal(poor.call('pm.host', { requires: CONTENT.four_play }).code, 'content_missing');
  assert.equal(poor.call('pm.host', { requires: 0 }).code, 'ok');
});

test('an invite accepted after the host started requiring DLC is refused with content_missing', () => {
  const env = makeHub();
  const host = greeted(env, 1, { content: ALL });
  const guest = greeted(env, 2, { content: 0 });
  befriend(host, guest);
  host.call('pm.host', { slots: 2 });
  const sent = host.call('invite.send', { player: guest.who.player });
  host.call('pm.host', { slots: 2, requires: CONTENT.getting_busy });
  assert.equal(guest.call('invite.accept', { invite: sent.invite }).code, 'content_missing');
});
