// Tests of the page text hook of the shared page scripts (web/js/util.js setPageTexts/pageText, docs/contract.md
// 4.4, W-19): Polish defaults unchanged, a product's texts replace them per key, every key the scripts use exists.
// Runs the real scripts without a DOM.
// Run from the tree root: node test/web/page_texts_test.js (test/scripts/page_texts/run.sh)
'use strict';

const assert = require('assert');
const fs = require('fs');
const path = require('path');
const vm = require('vm');

const kRoot = path.join(__dirname, '..', '..');
const kScripts = ['util', 'ota', 'log', 'memory', 'shell', 'notify_texts', 'notify_view'];

// A page element of the fake page: only what the upload functions touch.
function element() {
  return { hidden: false, disabled: false, style: {}, classList: { toggle() {}, remove() {}, add() {} } };
}

// A context with the shared scripts loaded, the page globals ota.js expects and the recorded messages and uploads.
function page() {
  const sent = [];
  const messages = [];
  const ctx = vm.createContext({
    XMLHttpRequest: class {
      constructor() { this.upload = {}; sent.push(this); }
      open() {}
      setRequestHeader() {}
      send() {}
    },
    console, setTimeout, clearTimeout, AbortController, Object, Promise,
    localStorage: { getItem: () => null, setItem() {}, removeItem() {} },
    document: { documentElement: {}, querySelector: () => element(), querySelectorAll: () => [],
      getElementById: () => element(), addEventListener() {} },
    window: { addEventListener() {}, matchMedia: () => ({ matches: false, addEventListener() {} }) },
    location: {}, navigator: {}, matchMedia: () => ({ matches: false, addEventListener() {} }),
  });
  for (const name of kScripts) {
    vm.runInContext(fs.readFileSync(path.join(kRoot, 'web', 'js', `${name}.js`), 'utf8'), ctx);
  }
  vm.runInContext('var holdPolling = false; var statusTimer = 0; var lastStatus = null; function pollStatus() {}' +
    'async function waitForRestart() { return false; }', ctx);
  ctx.setMsg = (el, text, kind) => messages.push({ text, kind });
  ctx.$ = () => element();
  return { ctx, sent, messages };
}

// Runs code in the page context and returns its value.
function run(p, code) {
  return vm.runInContext(code, p.ctx);
}

// Every key passed as a literal to pageText()/pagePlural() in the shared scripts.
function usedKeys() {
  const keys = new Set();
  for (const name of kScripts) {
    const src = fs.readFileSync(path.join(kRoot, 'web', 'js', `${name}.js`), 'utf8');
    for (const m of src.matchAll(/page(?:Text|Plural)\('([A-Za-z0-9_]+)'/g)) keys.add(m[1]);
    // notify_view.js: tt('Key') reads the page text notifyKey
    for (const m of src.matchAll(/\btt\('([A-Za-z0-9_]+)'/g)) keys.add(`notify${m[1]}`);
    for (const m of src.matchAll(/pageText\([^)]*\? '([A-Za-z0-9_]+)'\s*:\s*'([A-Za-z0-9_]+)'/g)) {
      keys.add(m[1]);
      keys.add(m[2]);
    }
  }
  return keys;
}

const tests = {
  // Without the hook the texts are today's Polish ones, places filled.
  default_text_is_polish() {
    const p = page();
    assert.strictEqual(run(p, "pageText('uploadPercent', { pct: 12 })"), 'Wysyłanie 12%');
    assert.strictEqual(run(p, "pageText('otaWaiting')"), 'Wgrano. Czekam na ponowny start urządzenia…');
  },
  // A missing parameter leaves its place empty.
  missing_parameter_is_empty() {
    const p = page();
    assert.strictEqual(run(p, "pageText('uploadRejected', { text: 'zły obraz' })"), 'Odrzucone: zły obraz');
  },
  // An unknown key shows as itself.
  unknown_key_shows_the_key() {
    const p = page();
    assert.strictEqual(run(p, "pageText('noSuchKey')"), 'noSuchKey');
  },
  // A product's text replaces the default of its key only.
  product_text_replaces_one_key() {
    const p = page();
    run(p, "setPageTexts({ uploadPercent: 'Uploading {pct}%' })");
    assert.strictEqual(run(p, "pageText('uploadPercent', { pct: 3 })"), 'Uploading 3%');
    assert.strictEqual(run(p, "pageText('otaTimeout')"), 'Przekroczony czas wysyłania.');
  },
  // Unknown keys and values of the wrong type are ignored.
  wrong_keys_and_types_ignored() {
    const p = page();
    run(p, "setPageTexts({ bogus: 'x', otaTimeout: 5, logEntryForms: ['a', 'b'] })");
    assert.strictEqual(run(p, "pageText('bogus')"), 'bogus');
    assert.strictEqual(run(p, "pageText('otaTimeout')"), 'Przekroczony czas wysyłania.');
    assert.strictEqual(run(p, "pagePlural('logEntryForms', 5)"), 'wpisów');
  },
  // setPageTexts with nothing changes nothing.
  empty_call_changes_nothing() {
    const p = page();
    run(p, 'setPageTexts(undefined)');
    assert.strictEqual(run(p, "pageText('logEmpty')"), 'Brak wpisów.');
  },
  // Plural forms: Polish one/few/many; an English set repeats "many" for "few".
  plural_forms() {
    const p = page();
    assert.deepStrictEqual(JSON.parse(run(p,
      "JSON.stringify([1, 3, 12, 25].map(n => pagePlural('logEntryForms', n)))")),
      ['wpis', 'wpisy', 'wpisów', 'wpisów']);
    run(p, "setPageTexts({ logEntryForms: ['entry', 'entries', 'entries'] })");
    assert.deepStrictEqual(JSON.parse(run(p,
      "JSON.stringify([1, 3].map(n => pagePlural('logEntryForms', n)))")), ['entry', 'entries']);
  },
  // The locale formats numbers.
  locale_formats_numbers() {
    const p = page();
    assert.strictEqual(run(p, 'nf(1.5, 1)'), '1,5');
    run(p, "setPageTexts({ locale: 'en-US' })");
    assert.strictEqual(run(p, 'nf(1.5, 1)'), '1.5');
  },
  // Network modes, reset names, theme names and signal words are replaced by their own keys.
  name_tables_replaced() {
    const p = page();
    run(p, "setPageTexts({ netModes: { ap: 'access point' }, resetNames: { brownout: 'brownout' }, " +
      "themeNames: { dark: 'dark' }, signalWords: ['None', 'Very weak', 'Weak', 'Good', 'Very good'] })");
    assert.strictEqual(run(p, 'NET_MODES.ap'), 'access point');
    assert.strictEqual(run(p, 'NET_MODES.sta'), 'klient Wi-Fi');
    assert.strictEqual(run(p, "resetName('brownout')"), 'brownout');
    assert.strictEqual(run(p, "resetName('power-on')"), 'włączenie zasilania');
    assert.strictEqual(run(p, 'THEME_NAMES.dark + THEME_NAMES.auto'), 'darksystemowy');
    assert.strictEqual(run(p, 'SIGNAL_WORDS[4]'), 'Very good');
  },
  // Signal words of the wrong length are ignored.
  signal_words_wrong_length_ignored() {
    const p = page();
    run(p, "setPageTexts({ signalWords: ['None'] })");
    assert.strictEqual(run(p, 'SIGNAL_WORDS[0]'), 'Brak sygnału');
  },
  // The upload uses the product's texts: a refusal and a broken connection.
  upload_messages_use_product_texts() {
    const p = page();
    run(p, "setPageTexts({ uploadRejected: 'Rejected: {text}{hint}', otaBroken: 'Connection lost.' })");
    run(p, 'otaFile = { size: 2048 }; uploadFirmware(false);');
    const xhr = p.sent[p.sent.length - 1];
    xhr.status = 400;
    xhr.responseText = '{"error":"bad image"}';
    xhr.onload();
    assert.deepStrictEqual(p.messages[p.messages.length - 1], { text: 'Rejected: bad image', kind: 'err' });
    run(p, 'otaFile = { size: 2048 }; uploadFirmware(false);');
    p.sent[p.sent.length - 1].onerror();
    assert.deepStrictEqual(p.messages[p.messages.length - 1], { text: 'Connection lost.', kind: 'err' });
  },
  // Every key the shared scripts use has a default text.
  every_used_key_has_a_default() {
    const p = page();
    const missing = [...usedKeys()].filter(k => run(p, `PAGE_TEXTS[${JSON.stringify(k)}]`) === undefined);
    assert.deepStrictEqual(missing, []);
    assert.ok(usedKeys().size > 80);
  },
  // No Polish literal is left in the shared scripts outside the default table and comments.
  no_polish_literals_outside_the_table() {
    const left = [];
    for (const name of kScripts) {
      const src = fs.readFileSync(path.join(kRoot, 'web', 'js', `${name}.js`), 'utf8');
      const body = name === 'util' ? src.replace(/var PAGE_TEXTS = {[\s\S]*?\n};/, '')
        .replace(/var NET_MODES = {[\s\S]*?};/, '').replace(/var RESET_NAMES = \[[\s\S]*?\];/, '')
        .replace(/var SIGNAL_WORDS = \[[\s\S]*?\];/, '').replace(/var THEME_NAMES = {[^}]*};/, '')
        : src.replace(/var NOTIFY_TEXTS = {[\s\S]*?\n};/, '');
      body.split('\n').forEach((line, i) => {
        const code = line.replace(/\/\/.*$/, '');
        if (/['`][^'`]*[ąćęłńóśźżĄĆĘŁŃÓŚŹŻ]/.test(code)) left.push(`${name}.js:${i + 1}`);
      });
    }
    assert.deepStrictEqual(left, []);
  },
};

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
