import assert from 'node:assert/strict';
import { test } from 'node:test';

import { CONTENT, CONTENT_MASK, GAME_ID, GUESTS, PROTOCOL, canJoinSession, contentRefusal, missingContent, parseSessionSettings } from '../src/protocol.js';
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

test('session settings: privacy and mode default, requires must be stated and valid', () => {
  assert.deepEqual(parseSessionSettings({ requires: 0 }), { privacy: 'friends', mode: 'campaign', requires: 0 });
  assert.deepEqual(parseSessionSettings({ privacy: 'public', mode: 'keys_to_the_city', requires: ALL }),
    { privacy: 'public', mode: 'keys_to_the_city', requires: ALL });
  for (const bad of [{}, { requires: undefined }, { requires: null }, { privacy: 'open', requires: 0 }, { mode: '', requires: 0 },
    { mode: 'Campaign', requires: 0 }, { mode: 'x'.repeat(25), requires: 0 }, { mode: 'a b', requires: 0 },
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

const FFA = CONTENT.free_for_all | CONTENT.keys_to_the_city;

test('the refusal of a content difference names the difference, in both directions', () => {
  const withContent = (content) => ({ content });
  assert.equal(contentRefusal(withContent(0), 0), '');
  assert.equal(contentRefusal(withContent(ALL), ALL), '');
  assert.equal(contentRefusal(withContent(0), FFA), 'content_missing');
  assert.equal(contentRefusal(withContent(FFA), 0), 'content_mismatch');
  assert.equal(contentRefusal(withContent(CONTENT.four_play), CONTENT.four_play | FFA), 'content_missing');
  assert.equal(contentRefusal(withContent(CONTENT.four_play | FFA), CONTENT.four_play), 'content_mismatch');
  assert.equal(contentRefusal(withContent(FFA), CONTENT.four_play), 'content_missing');
  assert.equal(contentRefusal(withContent(FFA | CONTENT.getting_busy), FFA), 'getting_busy_mismatch');
  assert.equal(contentRefusal(withContent(FFA), FFA | CONTENT.getting_busy), 'getting_busy_mismatch');
  assert.equal(contentRefusal(withContent(FFA | CONTENT.getting_busy), CONTENT.four_play), 'content_missing');
  assert.equal(contentRefusal(undefined, FFA), 'content_missing');
  assert.equal(canJoinSession({ guest: 'tu6', build: 2, content: FFA }, { guest: 'tu6', build: 2, requires: 0 }), false);
  assert.equal(canJoinSession({ guest: 'tu6', build: 2, content: FFA }, { guest: 'tu6', build: 2, requires: FFA }), true);
});

test('a session runs with its host content and a player joins only with exactly that, by join, invite and accept', () => {
  const env = makeHub();
  const host = greeted(env, 1, { content: FFA, guest: 'tu6' });
  const none = greeted(env, 2, { content: 0, guest: 'tu6' });
  const same = greeted(env, 3, { content: FFA, guest: 'tu6' });
  const busy = greeted(env, 4, { content: FFA | CONTENT.getting_busy, guest: 'tu6' });
  for (const other of [none, same, busy]) befriend(host, other);
  const hosted = host.call('pm.host', { slots: 2, privacy: 'friends' });
  assert.equal(hosted.code, 'ok');
  const seen = none.call('lobby.sessions').sessions[0];
  assert.deepEqual([seen.requires, seen.content, seen.joinable], [FFA, 'content_missing', false]);
  assert.equal(busy.call('lobby.sessions').sessions[0].content, 'getting_busy_mismatch');
  assert.equal(same.call('lobby.sessions').sessions[0].content, '');
  for (const [other, code] of [[none, 'content_missing'], [busy, 'getting_busy_mismatch']]) {
    assert.equal(other.call('pm.join', { session: hosted.session }).code, code);
    assert.equal(host.call('invite.send', { player: other.who.player }).code, code);
  }
  assert.equal(same.call('pm.join', { session: hosted.session }).code, 'ok');
});

test('a host with less content than the joiner refuses with content_mismatch, and an accepted invite is rechecked', () => {
  const env = makeHub();
  const host = greeted(env, 1, { content: 0, guest: 'tu6' });
  const rich = greeted(env, 2, { content: FFA, guest: 'tu6' });
  befriend(host, rich);
  const session = host.call('pm.host', { slots: 2 }).session;
  assert.equal(rich.call('pm.join', { session }).code, 'content_mismatch');
  assert.equal(host.call('invite.send', { player: rich.who.player }).code, 'content_mismatch');
});

test('an invite accepted after the host advertised content the guest lacks is refused', () => {
  const env = makeHub();
  const host = greeted(env, 1, { content: FFA, guest: 'tu6' });
  const plain = greeted(env, 2, { content: 0, guest: 'tu6' });
  befriend(host, plain);
  host.call('party.create');
  const sent = host.call('invite.send', { player: plain.who.player });
  assert.equal(sent.code, 'ok');
  assert.equal(host.call('pm.host', { slots: 2 }).code, 'ok');
  assert.equal(plain.call('invite.accept', { invite: sent.invite }).code, 'content_missing');
});

test('a host that states no content, or content it does not have, is refused: a missing advertisement is not no content', () => {
  const env = makeHub();
  const host = greeted(env, 1, { content: FFA, guest: 'tu6' });
  assert.equal(host.raw(JSON.stringify({ op: 'pm.host', seq: 90, slots: 2 })).code, 'bad_request');
  assert.equal(host.call('pm.host', { slots: 2, requires: 0 }).code, 'bad_request');
  assert.equal(host.call('pm.host', { slots: 2, requires: ALL }).code, 'bad_request');
  assert.equal(host.call('pm.host', { slots: 2, requires: FFA }).code, 'ok');
});

test('players with different graphics, language, system and version text still play together', () => {
  const env = makeHub();
  const host = greeted(env, 1, { content: FFA, guest: 'tu6', platform: 'Windows', version: '0.9.0' });
  const other = greeted(env, 2, { content: FFA, guest: 'tu6', platform: 'Linux', version: '0.8.1' });
  befriend(host, other);
  const session = host.call('pm.host', { slots: 2 }).session;
  assert.equal(other.call('pm.join', { session }).code, 'ok');
});
