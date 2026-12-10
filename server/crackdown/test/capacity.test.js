import assert from 'node:assert/strict';
import { test } from 'node:test';

import { startLobbyServer } from '../local/server.js';
import { Hub } from '../src/hub.js';
import { CAPABILITIES, GAME_ID, LIMITS, MAX_PARTY, PROTOCOL, ROOM_SLOTS } from '../src/protocol.js';
import { befriend, greeted, identity, makeHub } from './harness.js';

// The production directory: no maxParty override.
const production = () => makeHub({ maxParty: null });

test('Crackdown parties hold two players; the room engine keeps its four seats', () => {
  assert.equal(MAX_PARTY, 2);
  assert.equal(ROOM_SLOTS, 4);
  assert.equal(CAPABILITIES.max_party, 2);
  assert.equal(LIMITS.roomSockets, 2 * ROOM_SLOTS + 2);
  const env = production();
  assert.equal(env.connect(identity(1)).hello().capabilities.max_party, 2);
});

test('a second guest is turned away: invites, accepts and joins all answer party_full', () => {
  const env = production();
  const host = greeted(env, 1);
  const [b, c] = [greeted(env, 2), greeted(env, 3)];
  befriend(host, b);
  befriend(host, c);
  const session = host.call('pm.host', { privacy: 'friends' }).session;
  const toB = host.call('invite.send', { player: b.who.player });
  const toC = host.call('invite.send', { player: c.who.player });
  assert.equal(b.call('invite.accept', { invite: toB.invite }).slot, 2);
  assert.deepEqual(c.events('invite.ended').map((e) => e.reason), ['party_full']);
  assert.equal(c.call('invite.accept', { invite: toC.invite }).code, 'party_full');
  assert.equal(c.call('pm.join', { session }).code, 'party_full');
  assert.equal(host.call('invite.send', { player: c.who.player }).code, 'party_full');
  assert.equal(env.hub.stats().members, 2);
  assert.equal(env.hub.telemetrySummary(1).server.parties_reached_full, 1);
});

test('a session cannot ask for more than two slots', () => {
  const env = production();
  const host = greeted(env, 1);
  assert.equal(host.call('pm.host', { slots: 3 }).code, 'bad_request');
  assert.equal(host.call('pm.host', { slots: 1 }).code, 'bad_request');
  assert.equal(host.call('pm.host', { slots: 2 }).code, 'ok');
});

test('session settings survive the directory hibernating, and a dropped guest resumes its seat', () => {
  const env = production();
  const host = greeted(env, 1, { content: 1 });
  const guest = greeted(env, 2);
  befriend(host, guest);
  const session = host.call('pm.host', { privacy: 'public', mode: 'free_for_all', requires: 1 }).session;
  const woke = new Hub(env.host);
  env.rooms.hub = woke;
  for (const c of [host, guest]) c.hub = woke;
  const [row] = guest.call('lobby.sessions').sessions;
  assert.deepEqual([row.session, row.privacy, row.mode, row.requires, row.content], [session, 'public', 'free_for_all', 1, 'content_missing']);
  assert.equal(guest.call('pm.join', { session }).code, 'content_missing');
  const owner = env.connect(guest.who, { content: 1 });
  guest.drop();
  owner.hub = woke;
  assert.equal(owner.hello().code, 'ok');
  const joined = owner.call('pm.join', { session });
  assert.equal(joined.slot, 2);
  owner.drop();
  env.advance(LIMITS.graceMs - 1000);
  const back = env.connect(guest.who, { content: 1 });
  back.hub = woke;
  assert.equal(back.hello().code, 'ok');
  assert.equal(back.events('party.update').at(-1).party.match, joined.match);
  env.advance(5000);
  assert.equal(woke.stats().members, 2);
});

test('the development service enforces two players over real WebSockets', async () => {
  const server = await startLobbyServer({ port: 0 });
  const sockets = [];
  try {
    const open = async (n) => {
      const ws = new WebSocket(`ws://127.0.0.1:${server.port}/`);
      const inbox = [];
      ws.addEventListener('message', (e) => inbox.push(JSON.parse(e.data)));
      await new Promise((resolve, reject) => {
        ws.addEventListener('open', resolve, { once: true });
        ws.addEventListener('error', () => reject(new Error('handshake failed')), { once: true });
      });
      sockets.push(ws);
      let seq = 0;
      const call = async (op, body = {}) => {
        const mine = ++seq;
        ws.send(JSON.stringify({ op, seq: mine, ...body }));
        for (let i = 0; i < 200; i++) {
          const found = inbox.findIndex((m) => m.re === mine);
          if (found >= 0) return inbox.splice(found, 1)[0];
          await new Promise((resolve) => setTimeout(resolve, 10));
        }
        throw new Error('timed out');
      };
      const who = identity(n);
      const hello = await call('hello', { proto: PROTOCOL, game: GAME_ID, guest: 'tu6', build: 6, player: who.player, token: who.token,
        name: `P${n}`, version: '0.13.0', platform: 'Windows', content: 15 });
      return { call, who, hello };
    };
    const host = await open(61);
    assert.equal(host.hello.capabilities.max_party, 2);
    const session = (await host.call('pm.host', { privacy: 'public', mode: 'campaign', requires: 15 })).session;
    const first = await open(62);
    assert.equal((await first.call('pm.join', { session })).code, 'ok');
    const second = await open(63);
    assert.equal((await second.call('pm.join', { session })).code, 'party_full');
  } finally {
    for (const ws of sockets) ws.close();
    await server.close();
  }
});
