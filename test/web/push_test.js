// Tests of the shared status push of the page (web/js/push.js, docs/contract.md section 16): socket open, pushed
// documents, the fall back to polling on close, refusal, error, silence and bad frames, the bounded retry wait and
// stop().  Runs the real script without a DOM, with a fake socket, clock and timers.
// Run from the tree root: node test/web/push_test.js (test/scripts/web_push/run.sh)
'use strict';

const assert = require('assert');
const fs = require('fs');
const path = require('path');
const vm = require('vm');

const kRoot = path.join(__dirname, '..', '..');

// A fake browser around push.js: sockets made, timers, a clock moved by hand, and the calls of the page hooks.
function page(withSocket = true) {
  const sockets = [];
  const timers = new Map();
  let nextTimer = 1;
  let clock = 1000;
  const calls = { status: [], live: 0, down: 0 };
  // Fake WebSocket: records the address, closes on request (no events of its own).
  class FakeSocket {
    constructor(url) { this.url = url; this.closed = false; sockets.push(this); }
    close() { this.closed = true; }
  }
  const env = {
    WebSocket: withSocket ? FakeSocket : null,
    setTimeout: (fn, ms) => { const id = nextTimer++; timers.set(id, { fn, at: clock + ms }); return id; },
    clearTimeout: id => { timers.delete(id); },
    now: () => clock,
  };
  const ctx = vm.createContext({ location: { protocol: 'http:', host: '192.168.4.1' }, Date, JSON, Math });
  vm.runInContext(fs.readFileSync(path.join(kRoot, 'web', 'js', 'push.js'), 'utf8'), ctx);
  const push = ctx.createStatusPush({
    staleMs: 8000,
    onStatus: s => calls.status.push(s),
    onLive: () => { calls.live++; },
    onDown: () => { calls.down++; },
    env,
  });
  return {
    ctx, push, sockets, calls, timers,
    // Moves the clock by `ms` and runs the timers that are due.
    advance(ms) {
      clock += ms;
      for (const [id, t] of [...timers]) {
        if (t.at <= clock) { timers.delete(id); t.fn(); }
      }
    },
    last: () => sockets[sockets.length - 1],
  };
}

// Delivers a pushed text frame to socket `s`.
function deliver(s, text) {
  s.onmessage({ data: text });
}

const tests = {
  // resume() opens one socket on the page's host; a second resume() while it is open opens none.
  opens_one_socket_on_the_page_host() {
    const p = page();
    assert.strictEqual(p.push.resume(), true);
    assert.strictEqual(p.sockets.length, 1);
    assert.strictEqual(p.last().url, 'ws://192.168.4.1/api/ws');
    assert.strictEqual(p.push.resume(), false);
    assert.strictEqual(p.sockets.length, 1);
    assert.strictEqual(p.push.live(), false);
  },

  // An https page uses wss.
  uses_wss_on_an_https_page() {
    const p = page();
    p.ctx.location.protocol = 'https:';
    p.push.resume();
    assert.strictEqual(p.last().url, 'wss://192.168.4.1/api/ws');
  },

  // The first document makes the socket live once; every document goes to onStatus parsed, in order.
  message_goes_live_and_applies_each_document() {
    const p = page();
    p.push.resume();
    deliver(p.last(), '{"device":{"uptime_s":1}}');
    deliver(p.last(), '{"device":{"uptime_s":3}}');
    assert.strictEqual(p.push.live(), true);
    assert.strictEqual(p.calls.live, 1);
    assert.deepStrictEqual(JSON.parse(JSON.stringify(p.calls.status)),
      [{ device: { uptime_s: 1 } }, { device: { uptime_s: 3 } }]);
  },

  // A close after delivering: polling back at once (onDown), not live, the next socket only after the first wait.
  close_after_delivering_falls_back_to_polling() {
    const p = page();
    p.push.resume();
    deliver(p.last(), '{}');
    p.last().onclose({ code: 1001 });
    assert.strictEqual(p.push.live(), false);
    assert.strictEqual(p.calls.down, 1);
    assert.strictEqual(p.push.resume(), false);
    p.advance(4999);
    assert.strictEqual(p.push.resume(), false);
    p.advance(1);
    assert.strictEqual(p.push.resume(), true);
    assert.strictEqual(p.sockets.length, 2);
  },

  // A refusal (close before any document: cap, switch off, origin) never went live, so polling never stopped:
  // no onDown, and a retry wait.
  refusal_keeps_polling_and_waits() {
    const p = page();
    p.push.resume();
    p.last().onclose({ code: 1013 });
    assert.strictEqual(p.calls.live, 0);
    assert.strictEqual(p.calls.down, 0);
    assert.strictEqual(p.push.resume(), false);
    p.advance(5000);
    assert.strictEqual(p.push.resume(), true);
  },

  // An error followed by its close counts once: the wait is the first one, not the doubled one.
  error_then_close_counts_once() {
    const p = page();
    p.push.resume();
    const s = p.last();
    s.onerror({});
    assert.strictEqual(s.onclose, null);
    assert.strictEqual(s.closed, true);
    p.advance(5000);
    assert.strictEqual(p.push.resume(), true);
  },

  // The wait doubles after each failure up to the cap and starts again after a socket that delivered.
  retry_wait_doubles_to_the_cap_and_resets() {
    const p = page();
    const waits = [];
    for (let i = 0; i < 6; i++) {
      p.push.resume();
      p.last().onclose({ code: 1006 });
      let waited = 0;
      while (!p.push.resume()) { p.advance(1000); waited += 1000; }
      waits.push(waited);
      p.last().onclose({ code: 1006 });
      p.advance(1000000);
    }
    assert.deepStrictEqual(waits, [5000, 20000, 60000, 60000, 60000, 60000]);
    p.push.resume();
    deliver(p.last(), '{}');
    p.last().onclose({ code: 1001 });
    assert.strictEqual(p.push.resume(), false);
    p.advance(5000);
    assert.strictEqual(p.push.resume(), true);
  },

  // A socket silent for staleMs is closed and polling comes back; one below it stays.
  silent_socket_is_closed() {
    const p = page();
    p.push.resume();
    const s = p.last();
    deliver(s, '{}');
    p.advance(7999);
    assert.strictEqual(s.closed, false);
    deliver(s, '{}');
    p.advance(7999);
    assert.strictEqual(s.closed, false);
    p.advance(1);
    assert.strictEqual(s.closed, true);
    s.onclose && s.onclose({ code: 1006 });
    assert.strictEqual(p.push.live(), false);
  },

  // A frame that is not JSON ends the socket like a failure and is not applied.
  bad_frame_ends_the_socket() {
    const p = page();
    p.push.resume();
    deliver(p.last(), '{}');
    deliver(p.last(), 'not json');
    assert.strictEqual(p.push.live(), false);
    assert.strictEqual(p.calls.status.length, 1);
    assert.strictEqual(p.calls.down, 1);
  },

  // stop() closes without a failure: no onDown, no wait, and a later resume() opens a new socket at once.
  stop_closes_without_a_failure() {
    const p = page();
    p.push.resume();
    const s = p.last();
    deliver(s, '{}');
    p.push.stop();
    assert.strictEqual(s.closed, true);
    assert.strictEqual(p.push.live(), false);
    assert.strictEqual(p.calls.down, 0);
    assert.strictEqual(p.push.resume(), true);
    assert.strictEqual(p.sockets.length, 2);
  },

  // A browser without WebSocket never opens one and stays on polling.
  no_websocket_never_opens() {
    const p = page(false);
    assert.strictEqual(p.push.resume(), false);
    assert.strictEqual(p.push.live(), false);
  },
};

let failed = 0;
for (const [name, fn] of Object.entries(tests)) {
  try {
    fn();
    console.log(`OK   ${name}`);
  } catch (e) {
    failed++;
    console.log(`FAIL ${name}: ${e.message}`);
  }
}
console.log(`${Object.keys(tests).length} tests, ${failed} failed`);
process.exit(failed ? 1 : 0);
