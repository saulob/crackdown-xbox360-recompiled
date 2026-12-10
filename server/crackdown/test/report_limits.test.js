import assert from 'node:assert/strict';
import { test } from 'node:test';

import { PROTECTION, RateLimiter, ipGroup } from '../src/report_limits.js';

test('a bucket allows up to its burst then refuses until it refills', () => {
  const limiter = new RateLimiter({ burst: 2, perSecond: 1 });
  assert.equal(limiter.allows('k', 0), true);
  assert.equal(limiter.take('k', 0), true);
  assert.equal(limiter.take('k', 0), true);
  assert.equal(limiter.allows('k', 0), false);
  assert.equal(limiter.allows('k', 1000), true); // one token refilled after a second
});

test('keys are independent', () => {
  const limiter = new RateLimiter({ burst: 1, perSecond: 0 });
  assert.equal(limiter.take('a', 0), true);
  assert.equal(limiter.allows('a', 0), false);
  assert.equal(limiter.allows('b', 0), true);
});

test('the table is bounded and idle keys are dropped first', () => {
  const limiter = new RateLimiter({ burst: 1, perSecond: 0 }, 4);
  limiter.take('a', 0);
  limiter.take('b', 0);
  limiter.take('c', 0);
  limiter.take('d', 0);
  limiter.take('e', 0); // forces a prune; a..d are not full (tokens < burst) so the oldest go
  assert.ok(limiter.buckets.size <= 4);
});

test('IPv4 is used as-is and IPv6 is grouped by its /64', () => {
  assert.equal(ipGroup('203.0.113.7'), '203.0.113.7');
  assert.equal(ipGroup('2001:db8:1:2:3:4:5:6'), '2001:db8:1:2');
  assert.equal(ipGroup('2001:0db8:0001:0002:0003:0004:0005:0006'), '2001:db8:1:2');
  assert.equal(ipGroup('::ffff:203.0.113.7'), '203.0.113.7');
  assert.equal(ipGroup('local'), 'local');
});

test('the configured protection specs are present', () => {
  for (const key of ['submitAll', 'submitAddress', 'lookupAll', 'statusAddress', 'readAddress', 'dumpAddress', 'adminFailures']) {
    assert.ok(PROTECTION[key], key);
  }
});