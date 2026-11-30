// Tests of the time column of the log view (web/js/log.js, espPlatform 0.12.0): the clock pair of a GET /api/logs
// reply, the Unix time of an entry across the millis() wrap, the local "YYYY-MM-DD HH:MM:SS" form, the seconds form
// without a set clock and the time column of the saved file.  Runs the real scripts without a DOM, in UTC.
// 0.12.1: while holdPolling is set (an upload or a restart) the log is not read, and a read failing after the hold
// began shows no error.
// Run from the tree root: node test/web/log_test.js (test/scripts/log_view/run.sh)
'use strict';

process.env.TZ = 'UTC';

const assert = require('assert');
const fs = require('fs');
const path = require('path');
const vm = require('vm');

const kRoot = path.join(__dirname, '..', '..');
// 2026-11-11 10:00:00 UTC
const kEpoch = 1794391200;

// A context with util.js and log.js loaded (no DOM: only the pure time functions are called).
function page() {
  const ctx = vm.createContext({
    console, setTimeout, clearTimeout, AbortController, Object, Promise, Date, Number, String, Math,
    localStorage: { getItem: () => null, setItem() {}, removeItem() {} },
    document: { documentElement: {}, querySelector: () => null, querySelectorAll: () => [],
      getElementById: () => null, addEventListener() {} },
    window: { addEventListener() {}, matchMedia: () => ({ matches: false, addEventListener() {} }) },
    location: {}, navigator: {}, matchMedia: () => ({ matches: false, addEventListener() {} }),
  });
  for (const name of ['util', 'log']) {
    vm.runInContext(fs.readFileSync(path.join(kRoot, 'web', 'js', `${name}.js`), 'utf8'), ctx);
  }
  return ctx;
}

// Runs code in context `ctx` and returns its value.
function run(ctx, code) {
  return vm.runInContext(code, ctx);
}

const tests = {
  // A reply with a set clock gives the pair; epoch 0, a missing uptime or no reply gives null.
  clock_pair_of_reply() {
    const ctx = page();
    assert.strictEqual(run(ctx, `JSON.stringify(logClockOf({ epoch: ${kEpoch}, uptime_ms: 5000 }))`),
      `{"epoch":${kEpoch},"up":5000}`);
    assert.strictEqual(run(ctx, 'logClockOf({ epoch: 0, uptime_ms: 5000 })'), null);
    assert.strictEqual(run(ctx, `logClockOf({ epoch: ${kEpoch} })`), null);
    assert.strictEqual(run(ctx, 'logClockOf(undefined)'), null);
  },
  // An entry before, at and after the pair's uptime.
  wall_time_of_entry() {
    const ctx = page();
    const c = `({ epoch: ${kEpoch}, up: 5000 })`;
    assert.strictEqual(run(ctx, `logWallMs(3500, ${c})`), kEpoch * 1000 - 1500);
    assert.strictEqual(run(ctx, `logWallMs(5000, ${c})`), kEpoch * 1000);
    assert.strictEqual(run(ctx, `logWallMs(5250, ${c})`), kEpoch * 1000 + 250);
  },
  // An entry stamped before the millis() wrap, read after it: still 300 ms before the pair.
  wall_time_across_wrap() {
    const ctx = page();
    assert.strictEqual(run(ctx, `logWallMs(4294967196, { epoch: ${kEpoch}, up: 200 })`), kEpoch * 1000 - 300);
  },
  // Local date and time, 24 h, zero-padded.
  local_date_form() {
    const ctx = page();
    assert.strictEqual(run(ctx, `logDate(${kEpoch * 1000 - 1500})`), '2026-11-11 09:59:58');
    assert.strictEqual(run(ctx, `logDate(Date.UTC(2026, 0, 2, 3, 4, 5))`), '2026-01-02 03:04:05');
  },
  // Without a set clock: seconds since start with the page's decimal comma.
  time_without_clock() {
    const ctx = page();
    assert.strictEqual(run(ctx, 'logTime(288838)'), '288,838');
  },
  // With a set clock: the local date and time of the entry.
  time_with_clock() {
    const ctx = page();
    run(ctx, `logClock = { epoch: ${kEpoch}, up: 5000 }`);
    assert.strictEqual(run(ctx, 'logTime(3500)'), '2026-11-11 09:59:58');
  },
  // Saved file: seconds with the dot without a clock, date and time with milliseconds with it.
  file_time_column() {
    const ctx = page();
    assert.strictEqual(run(ctx, 'logFileTime(288838)'), '   288.838');
    run(ctx, `logClock = { epoch: ${kEpoch}, up: 5000 }`);
    assert.strictEqual(run(ctx, 'logFileTime(3500)'), '2026-11-11 09:59:58.500');
    assert.strictEqual(run(ctx, 'logFileTime(5007)'), '2026-11-11 10:00:00.007');
  },
  // Held: no read of /api/logs, no message, the next try planned.
  async held_poll_reads_nothing() {
    const ctx = held(true, () => Promise.reject(new Error('most nie odpowiada')));
    await run(ctx, 'pollLogs()');
    assert.deepStrictEqual(ctx.calls, []);
    assert.deepStrictEqual(ctx.msgs, []);
    assert.strictEqual(run(ctx, 'logTimer !== null'), true);
    run(ctx, 'clearTimeout(logTimer)');
  },
  // A read failing after the hold began (an upload started meanwhile) shows no error.
  async read_failing_under_hold_is_quiet() {
    const ctx = held(false, () => { ctx.holdPolling = true; return Promise.reject(new Error('most nie odpowiada')); });
    await run(ctx, 'pollLogs()');
    assert.deepStrictEqual(ctx.calls, ['/api/logs?since=0']);
    assert.deepStrictEqual(ctx.msgs, []);
    run(ctx, 'clearTimeout(logTimer)');
  },
  // Not held: a failing read shows the reason and the next try.
  async read_failing_shows_reason() {
    const ctx = held(false, () => Promise.reject(new Error('most nie odpowiada')));
    await run(ctx, 'pollLogs()');
    assert.deepStrictEqual(ctx.msgs, [['Nie udało się odczytać dziennika: most nie odpowiada. Kolejna próba za ' +
      `${run(ctx, 'LOG_PERIOD_MS') / 1000} s.`, 'err']]);
    run(ctx, 'clearTimeout(logTimer)');
  },
};

// A page on "Serwis" with holdPolling `hold`, api() answered by `reply` and recorded in ctx.calls, setMsg in ctx.msgs
// (only the non-empty ones).
function held(hold, reply) {
  const ctx = page();
  ctx.calls = [];
  ctx.msgs = [];
  run(ctx, `var activeTab = 'system'; var logPaused = false; var logNext = 0; var holdPolling = ${hold};`);
  ctx.api = url => { ctx.calls.push(url); return reply(); };
  ctx.$ = () => ({});
  ctx.setMsg = (el, text, kind) => { if (text) ctx.msgs.push([text, kind]); };
  return ctx;
}

// Runs every test and prints the failures and a total.
async function main() {
  let failed = 0;
  for (const [name, test] of Object.entries(tests)) {
    try {
      await test();
    } catch (e) {
      failed += 1;
      console.log(`FAIL ${name}: ${e.message}`);
    }
  }
  console.log(`${Object.keys(tests).length} tests, ${failed} failed`);
  process.exit(failed ? 1 : 0);
}

main();
