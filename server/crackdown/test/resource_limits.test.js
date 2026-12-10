import assert from 'node:assert/strict';
import { test } from 'node:test';

import { LIMITS } from '../src/protocol.js';
import { greeted, makeHub } from './harness.js';

test('the new limits are what the contract documents', () => {
  assert.deepEqual([LIMITS.lobbySessions, LIMITS.adminSessions, LIMITS.adminPlayers, LIMITS.modeChars],
    [50, 200, 200, 24]);
});

test('the dashboard lists of live sessions and signed-in players are bounded', () => {
  const env = makeHub({ local: true });
  const count = Math.max(LIMITS.adminSessions, LIMITS.adminPlayers) + 3;
  for (let i = 0; i < count; i++) {
    assert.equal(greeted(env, 1000 + i, { ip: '127.0.0.1' }).call('pm.host', { slots: 2, privacy: 'public' }).code, 'ok');
  }
  assert.equal(env.hub.metricsSummary().live_sessions.length, LIMITS.adminSessions);
  assert.equal(env.hub.adminPlayers().players.length, LIMITS.adminPlayers);
  const viewer = greeted(env, 1, { ip: '127.0.0.1' });
  assert.equal(viewer.call('lobby.sessions').sessions.length, LIMITS.lobbySessions);
  assert.ok(viewer.call('pm.search').sessions.length <= LIMITS.searchResults);
});

test('a live session row for the dashboard carries names but no account, friend code, token or address', () => {
  const env = makeHub();
  const host = greeted(env, 1, { content: 15 });
  host.call('pm.host', { slots: 2, privacy: 'friends', mode: 'getting_busy', requires: 15 });
  const [row] = env.hub.metricsSummary().live_sessions;
  assert.deepEqual(Object.keys(row).sort(), ['age_ms', 'build', 'capacity', 'guest', 'guest_name', 'host_name', 'id', 'mode',
    'platforms', 'players', 'privacy', 'relayed', 'requires', 'states', 'transport']);
  assert.deepEqual([row.mode, row.privacy, row.requires, row.players, row.capacity], ['getting_busy', 'friends', 15, 1, 2]);
  const text = JSON.stringify(row);
  assert.ok(!text.includes(host.who.player) && !text.includes(host.who.token));
  assert.doesNotMatch(text, /[A-Z0-9]{4}-[A-Z0-9]{4}|\d+\.\d+\.\d+\.\d+/);
});
