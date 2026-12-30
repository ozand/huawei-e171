// Resilient fetch & capability helper for e171-net Web UI (#41).
// Adapted from ozespos/web/shell/boot-fetch.js & capabilities.js.
(function (root) {
  function makeFetchJSON({ fetch: fn, sleep, AbortSignal: AS } = {}) {
    fn = fn || (root && root.fetch && root.fetch.bind(root));
    sleep = sleep || (ms => new Promise(r => setTimeout(r, ms)));
    AS = AS || (typeof AbortSignal !== 'undefined' ? AbortSignal : null);
    return async function fetchJSON(url, { tries = 4, timeout = 6000, headers, method, body } = {}) {
      let lastErr;
      for (let i = 0; i < tries; i++) {
        const last = i === tries - 1;
        let r;
        try {
          const opts = { cache: 'no-store', method: method || 'GET', headers: headers || {}, body };
          if (AS && AS.timeout) opts.signal = AS.timeout(timeout);
          r = await fn(url, opts);
        } catch (e) {
          lastErr = e;
          if (!last) await sleep(250 * (i + 1));
          continue;
        }
        if (r.status === 502 || r.status === 503 || r.status === 504) {
          const ra = parseFloat(r.headers && r.headers.get && r.headers.get('Retry-After')) || 0;
          if (!last) await sleep(ra ? ra * 1000 : 250 * (i + 1));
          continue;
        }
        if (!r.ok) {
          const err = new Error('HTTP ' + r.status);
          err.status = r.status;
          throw err;
        }
        try { return await r.json(); }
        catch (e) { e.parseFailure = true; throw e; }
      }
      throw lastErr || new Error('exhausted retries: ' + url);
    };
  }

  function makeLoadState(fetchJSON) {
    return async function loadState(url, opts) {
      try {
        const data = await fetchJSON(url, opts);
        if (!data || typeof data !== 'object' || Object.keys(data).length === 0)
          return { state: 'absent' };
        return { state: 'found', data };
      } catch (e) {
        if (e && e.parseFailure) return { state: 'absent', corrupt: true };
        return { state: 'unreachable', error: String((e && e.message) || e) };
      }
    };
  }

  function getCapInfo(loc, secureFlag) {
    loc = loc || (root && root.location) || {};
    const secure = secureFlag !== undefined ? !!secureFlag : !!(root && root.isSecureContext);
    const origin = loc.origin || '';
    const proto = loc.protocol || '';
    const isHttps = proto === 'https:' || origin.startsWith('https://');
    let label = 'HTTP (insecure)';
    if (isHttps) label = 'HTTPS';
    else if (secure) label = 'HTTP (localhost)';
    return {
      secure, isHttps, origin, label,
      hint: isHttps ? 'HTTPS Secure Context — Clipboard, Crypto, and local AI APIs enabled.' :
        secure ? 'Plain HTTP on localhost/loopback — browser treats it as Secure Context (likely SSH tunnel).' :
        'Plain HTTP non-localhost — WebGPU/SW/Clipboard restricted. Use Tailscale HTTPS or chrome://flags/#unsafely-treat-insecure-origin-as-secure'
    };
  }

  const api = { makeFetchJSON, makeLoadState, getCapInfo };
  if (typeof module !== 'undefined' && module.exports) module.exports = api;
  else root.E171Net = api;
})(typeof globalThis !== 'undefined' ? globalThis : this);
