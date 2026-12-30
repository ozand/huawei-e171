import test from 'node:test';
import assert from 'node:assert/strict';
import { createRequire } from 'node:module';

const require = createRequire(import.meta.url);
const { makeFetchJSON, makeLoadState, getCapInfo } = require('../www/boot-fetch.js');

test('retries on 503 and honors Retry-After', async () => {
  let calls = 0;
  const slept = [];
  const fetchJSON = makeFetchJSON({
    fetch: async () => {
      calls++;
      if (calls === 1) return { status: 503, ok: false, headers: { get: k => k === 'Retry-After' ? '0.01' : null } };
      return { status: 200, ok: true, json: async () => ({ ok: true }) };
    },
    sleep: async ms => slept.push(ms)
  });
  const res = await fetchJSON('/api/status', { tries: 3 });
  assert.deepEqual(res, { ok: true });
  assert.equal(calls, 2);
  assert.deepEqual(slept, [10]);
});

test('fails fast on 401 without retrying', async () => {
  let calls = 0;
  const fetchJSON = makeFetchJSON({
    fetch: async () => { calls++; return { status: 401, ok: false, headers: { get: () => null } }; },
    sleep: async () => {}
  });
  await assert.rejects(() => fetchJSON('/api/status', { tries: 4 }), /HTTP 401/);
  assert.equal(calls, 1);
});

test('loadState classifies found, absent, and unreachable', async () => {
  const mk = fn => makeLoadState(makeFetchJSON({ fetch: fn, sleep: async () => {} }));
  assert.equal((await mk(async () => ({ ok: true, status: 200, json: async () => ({ a: 1 }) }))('/x')).state, 'found');
  assert.equal((await mk(async () => ({ ok: true, status: 200, json: async () => ({}) }))('/x')).state, 'absent');
  assert.equal((await mk(async () => ({ ok: false, status: 404, headers: { get: () => null } }))('/x', { tries: 1 })).state, 'unreachable');
});

test('getCapInfo distinguishes HTTPS, HTTP localhost, and HTTP insecure', () => {
  const h = getCapInfo({ origin: 'https://x.ts.net:8443', protocol: 'https:' }, true);
  assert.equal(h.label, 'HTTPS');
  assert.equal(h.isHttps, true);
  const lh = getCapInfo({ origin: 'http://127.0.0.1:18080', protocol: 'http:' }, true);
  assert.equal(lh.label, 'HTTP (localhost)');
  assert.equal(lh.isHttps, false);
  const inc = getCapInfo({ origin: 'http://e171.local', protocol: 'http:' }, false);
  assert.equal(inc.label, 'HTTP (insecure)');
  assert.equal(inc.secure, false);
});
