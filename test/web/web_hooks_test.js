// Tests of the product hooks of the shared page scripts (web/js/util.js, web/js/ota.js, docs/contract.md 4.1, 4.2 and
// 15): the extra request headers, the request cache mode, the product's upload query and refusal, the upload
// login refusal.
// Runs the real scripts without a DOM.
// Run from the tree root: node test/web/web_hooks_test.js (test/scripts/web_hooks/run.sh)
'use strict';

const assert = require('assert');
const fs = require('fs');
const path = require('path');
const vm = require('vm');

const kRoot = path.join(__dirname, '..', '..');

// A page element of the fake page: only what the upload functions touch.
function element() {
  return { hidden: false, disabled: false, style: {}, classList: { toggle() {}, remove() {}, add() {} } };
}

// Fake XMLHttpRequest that records the address and the headers; every instance lands in `sent`.
function fakeXhr(sent) {
  return class {
    constructor() { this.headers = {}; this.upload = {}; sent.push(this); }
    open(method, url) { this.method = method; this.url = url; }
    setRequestHeader(name, value) { this.headers[name] = value; }
    send() { this.sentBody = true; }
  };
}

// A context with util.js and ota.js loaded, page functions the scripts expect from their page and the recorded XHRs.
function page() {
  const sent = [];
  const messages = [];
  const ctx = vm.createContext({
    XMLHttpRequest: fakeXhr(sent), console, setTimeout, clearTimeout, AbortController, Object, Promise,
    localStorage: { getItem: () => null, setItem() {}, removeItem() {} },
    document: { documentElement: {}, querySelector: () => element(), querySelectorAll: () => [],
      getElementById: () => element(), addEventListener() {} },
    window: { addEventListener() {}, matchMedia: () => ({ matches: false, addEventListener() {} }) },
    location: {}, navigator: {}, matchMedia: () => ({ matches: false, addEventListener() {} }),
  });
  for (const name of ['util', 'ota']) {
    vm.runInContext(fs.readFileSync(path.join(kRoot, 'web', 'js', `${name}.js`), 'utf8'), ctx);
  }
  // What a product page keeps: the status polling and the message line.
  vm.runInContext('var holdPolling = false; var statusTimer = 0; var lastStatus = null; function pollStatus() {}' +
    'async function waitForRestart() { return false; }', ctx);
  ctx.setMsg = (el, text, kind) => messages.push({ text, kind });
  ctx.$ = () => element();
  return { ctx, sent, messages };
}

// Runs an upload of a big enough file and returns its XHR.
function upload(p, force = false) {
  p.ctx.otaFile = { size: 2048 };
  vm.runInContext(`otaFile = { size: 2048 }; uploadFirmware(${force});`, p.ctx);
  return p.sent[p.sent.length - 1];
}

const tests = {
  // Without the hook: only the login goes with a state change, nothing throws.
  no_headers_hook_sends_only_the_login() {
    const p = page();
    vm.runInContext("setRequestAuth({ header: () => 'Basic x', refused() {}, hint: '' });", p.ctx);
    const opts = vm.runInContext("requestOptions({ method: 'POST' }, null)", p.ctx);
    assert.deepStrictEqual(JSON.parse(JSON.stringify(opts.headers)), { Authorization: 'Basic x' });
  },
  // The hook's headers go with a state change next to the login.
  headers_hook_on_a_state_change() {
    const p = page();
    vm.runInContext("setRequestAuth({ header: () => 'Basic x', refused() {}, hint: '', " +
      "headers: () => ({ 'X-Requested-With': 'fetch' }) });", p.ctx);
    const opts = vm.runInContext("requestOptions({ method: 'POST' }, null)", p.ctx);
    assert.deepStrictEqual(JSON.parse(JSON.stringify(opts.headers)),
      { 'X-Requested-With': 'fetch', Authorization: 'Basic x' });
  },
  // A plain read carries neither the login nor the extra headers.
  headers_hook_not_on_a_plain_read() {
    const p = page();
    vm.runInContext("setRequestAuth({ header: () => 'Basic x', refused() {}, hint: '', " +
      "headers: () => ({ 'X-Requested-With': 'fetch' }) });", p.ctx);
    const opts = vm.runInContext("requestOptions({ method: 'GET', password: null }, null)", p.ctx);
    assert.deepStrictEqual(JSON.parse(JSON.stringify(opts.headers)), {});
  },
  // The login wins over a header of the same name from the hook.
  login_wins_over_the_hook() {
    const p = page();
    vm.runInContext("setRequestAuth({ header: () => 'Basic x', refused() {}, hint: '', " +
      "headers: () => ({ Authorization: 'other' }) });", p.ctx);
    const opts = vm.runInContext("requestOptions({ method: 'POST' }, null)", p.ctx);
    assert.strictEqual(opts.headers.Authorization, 'Basic x');
  },
  // A hook returning nothing adds nothing.
  headers_hook_returning_nothing() {
    const p = page();
    vm.runInContext("setRequestAuth({ header: () => '', refused() {}, hint: '', headers: () => null });", p.ctx);
    const opts = vm.runInContext("requestOptions({ method: 'POST' }, null)", p.ctx);
    assert.deepStrictEqual(JSON.parse(JSON.stringify(opts.headers)), {});
  },
  // Without a cache option a request is never kept by the browser.
  cache_mode_default_no_store() {
    const p = page();
    const opts = vm.runInContext("requestOptions({ method: 'GET', password: null }, null)", p.ctx);
    assert.strictEqual(opts.cache, 'no-store');
  },
  // A given cache option reaches fetch() unchanged.
  cache_mode_override() {
    const p = page();
    const opts = vm.runInContext("requestOptions({ method: 'GET', password: null, cache: 'no-cache' }, null)", p.ctx);
    assert.strictEqual(opts.cache, 'no-cache');
  },
  // request() and api() pass the cache option on to fetch(), 'no-store' without it.
  async cache_mode_through_api() {
    const p = page();
    const seen = [];
    p.ctx.fetch = async (url, opts) => {
      seen.push(opts.cache);
      return { ok: true, status: 200, text: async () => '{}' };
    };
    await vm.runInContext("api('/api/x')", p.ctx);
    await vm.runInContext("api('/api/x', { cache: 'no-cache' })", p.ctx);
    assert.deepStrictEqual(seen, ['no-store', 'no-cache']);
  },
  // The image upload carries the extra headers too.
  upload_carries_the_extra_headers() {
    const p = page();
    vm.runInContext("setRequestAuth({ header: () => 'Basic x', refused() {}, hint: '', " +
      "headers: () => ({ 'X-Requested-With': 'fetch' }) });", p.ctx);
    const xhr = upload(p);
    assert.deepStrictEqual(xhr.headers, { 'Content-Type': 'application/octet-stream',
      'X-Requested-With': 'fetch', Authorization: 'Basic x' });
  },
  // The address for every mix of force and the product's query.
  upload_address() {
    const p = page();
    assert.strictEqual(p.ctx.otaUploadUrl(false, ''), '/api/ota');
    assert.strictEqual(p.ctx.otaUploadUrl(true, ''), '/api/ota?force=1');
    assert.strictEqual(p.ctx.otaUploadUrl(false, 'switch=1'), '/api/ota?switch=1');
    assert.strictEqual(p.ctx.otaUploadUrl(true, 'switch=1'), '/api/ota?force=1&switch=1');
  },
  // Without a product's part the upload goes to the plain address; force adds only its flag.
  upload_without_hooks_keeps_the_address() {
    const p = page();
    assert.strictEqual(upload(p).url, '/api/ota');
    assert.strictEqual(upload(p, true).url, '/api/ota?force=1');
  },
  // query() is asked at every upload.
  query_hook_asked_at_every_upload() {
    const p = page();
    vm.runInContext("var q = ''; setOtaProduct({ query: () => q });", p.ctx);
    assert.strictEqual(upload(p).url, '/api/ota');
    vm.runInContext("q = 'switch=1';", p.ctx);
    assert.strictEqual(upload(p).url, '/api/ota?switch=1');
  },
  // Only 409 with field "product" is the product's refusal: below, at and beside it.
  product_refusal_rule() {
    const p = page();
    assert.strictEqual(p.ctx.isProductRefusal(409, 'product'), true);
    assert.strictEqual(p.ctx.isProductRefusal(409, 'board'), false);
    assert.strictEqual(p.ctx.isProductRefusal(400, 'product'), false);
    assert.strictEqual(p.ctx.isProductRefusal(409, ''), false);
  },
  // The refusal reaches the hook with the firmware's text; its answer goes behind the reason, and resend sends again.
  refused_hook_on_a_product_refusal() {
    const p = page();
    vm.runInContext("var seen = null; var again = null; setOtaProduct({ refused: (text, resend) => { seen = text; " +
      "again = resend; return ' Przełączyć?'; } });", p.ctx);
    const xhr = upload(p);
    xhr.status = 409;
    xhr.responseText = JSON.stringify({ error: 'inny produkt', field: 'product' });
    xhr.onload();
    assert.strictEqual(vm.runInContext('seen', p.ctx), 'inny produkt');
    assert.strictEqual(p.messages[p.messages.length - 1].text, 'Odrzucone: inny produkt Przełączyć?');
    const count = p.sent.length;
    vm.runInContext('otaFile = { size: 2048 }; again();', p.ctx);
    assert.strictEqual(p.sent.length, count + 1);
  },
  // Another board's 409 does not reach the hook.
  refused_hook_not_on_another_refusal() {
    const p = page();
    vm.runInContext("var calls = 0; setOtaProduct({ refused: () => { calls += 1; return 'x'; } });", p.ctx);
    const xhr = upload(p);
    xhr.status = 409;
    xhr.responseText = JSON.stringify({ error: 'inna płytka', field: 'board' });
    xhr.onload();
    assert.strictEqual(vm.runInContext('calls', p.ctx), 0);
    assert.strictEqual(p.messages[p.messages.length - 1].text, 'Odrzucone: inna płytka');
  },
  // A 401 of an upload reaches requestAuth.refused and shows the product's hint.
  upload_401_goes_to_the_login_hooks() {
    const p = page();
    vm.runInContext("var refusedWith = []; setRequestAuth({ header: () => '', refused: s => refusedWith.push(s), " +
      "hint: 'zaloguj się' });", p.ctx);
    const xhr = upload(p);
    xhr.status = 401;
    xhr.responseText = JSON.stringify({ error: 'wymagane logowanie' });
    xhr.onload();
    assert.deepStrictEqual(Array.from(vm.runInContext('refusedWith', p.ctx)), [401]);
    assert.strictEqual(p.messages[p.messages.length - 1].text, 'Odrzucone: zaloguj się');
  },
  // A 403 reaches requestAuth.refused and keeps the device's reason; without a hint a 401 keeps it too.
  upload_403_and_401_without_hint_keep_the_reason() {
    const p = page();
    vm.runInContext("var refusedWith = []; setRequestAuth({ header: () => '', refused: s => refusedWith.push(s), " +
      "hint: '' });", p.ctx);
    for (const status of [403, 401]) {
      const xhr = upload(p);
      xhr.status = status;
      xhr.responseText = JSON.stringify({ error: 'odmowa' });
      xhr.onload();
      assert.strictEqual(p.messages[p.messages.length - 1].text, 'Odrzucone: odmowa');
    }
    assert.deepStrictEqual(Array.from(vm.runInContext('refusedWith', p.ctx)), [403, 401]);
  },
  // Another refusal does not reach requestAuth.refused.
  upload_400_not_a_login_refusal() {
    const p = page();
    vm.runInContext("var calls = 0; setRequestAuth({ header: () => '', refused: () => { calls += 1; }, hint: 'h' });",
      p.ctx);
    const xhr = upload(p);
    xhr.status = 400;
    xhr.responseText = JSON.stringify({ error: 'zły obraz' });
    xhr.onload();
    assert.strictEqual(vm.runInContext('calls', p.ctx), 0);
    assert.strictEqual(p.messages[p.messages.length - 1].text, 'Odrzucone: zły obraz');
  },
  // Without the hook a product refusal only shows the reason.
  product_refusal_without_a_hook() {
    const p = page();
    const xhr = upload(p);
    xhr.status = 409;
    xhr.responseText = JSON.stringify({ error: 'inny produkt', field: 'product' });
    xhr.onload();
    assert.strictEqual(p.messages[p.messages.length - 1].text, 'Odrzucone: inny produkt');
  },
};

// Runs every test in order (an async one is awaited) and exits with the result.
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
