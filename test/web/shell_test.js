// Tests of the page shell of the shared page scripts (web/js/shell.js with web/js/util.js, docs/mobile-ui.md,
// web/design.md): the section table checks, hash routing, the "Więcej" entry, the bottom sheet, the session lock
// (one mode, op. 2026-11-07), the dark default theme and the page texts of the shell.
// Runs the real scripts on the fake DOM of test/web/support/fake_dom.js.
// Run from the tree root: node test/web/shell_test.js (test/scripts/shell/run.sh)
'use strict';

const assert = require('assert');
const fs = require('fs');
const path = require('path');
const vm = require('vm');
const { makeDocument, Event } = require('./support/fake_dom');

const kRoot = path.join(__dirname, '..', '..');
const kIds = ['overview', 'list', 'settings', 'network', 'system', 'log'];
// The keys of SHELL_ICONS in their order (contract 12.3, 0.36.0 added the last four).
const kIconKeys = ['overview', 'list', 'home', 'warning', 'gear', 'plug', 'chip', 'memory', 'wrench', 'more', 'search',
  'close', 'sun-moon', 'lock', 'file', 'wave-square', 'bell', 'qrcode'];

// A page with the shell header and one section (with a heading) per id, util.js and shell.js loaded.
function page(ids = kIds, extra = []) {
  const doc = makeDocument();
  const errors = [];
  const win = { listeners: {}, scrolled: 0 };
  win.addEventListener = (type, fn) => { (win.listeners[type] = win.listeners[type] || []).push(fn); };
  win.scrollTo = () => { win.scrolled += 1; };
  const location = { hash: '' };
  const history = { replaceState(_s, _t, url) { location.hash = url; } };
  doc.navigate = href => {
    location.hash = href;
    (win.listeners.hashchange || []).forEach(fn => fn());
  };
  const head = doc.createElement('header');
  head.id = 'shell-head';
  const brand = doc.createElement('a');
  brand.className = 'brand';
  head.append(brand);
  const main = doc.createElement('main');
  for (const id of ids) {
    const sec = doc.createElement('section');
    sec.setAttribute('data-section', id);
    sec.append(doc.createElement('h2'));
    main.append(sec);
  }
  doc.body.append(head, main);
  const store = new Map();
  const media = { wide: false, fns: [] }; // the 960 px query: its state and its change listeners
  const ctx = vm.createContext({
    document: doc, window: win, location, history, Object, Promise, Set, Map, Error, setTimeout, clearTimeout,
    console: { error: m => errors.push(m), log() {}, warn() {} },
    localStorage: { getItem: k => store.get(k) ?? null, setItem: (k, v) => store.set(k, v),
      removeItem: k => store.delete(k) },
    matchMedia: q => ({ get matches() { return q === '(min-width: 960px)' && media.wide; },
      addEventListener(_t, fn) { if (q === '(min-width: 960px)') media.fns.push(fn); } }), getComputedStyle: () => ({
      getPropertyValue: () => '' }),
  });
  for (const name of ['util', 'shell', ...extra]) {
    vm.runInContext(fs.readFileSync(path.join(kRoot, 'web', 'js', `${name}.js`), 'utf8'), ctx);
  }
  return { ctx, doc, win, location, errors, store, media };
}

// A page with a theme-color meta (applyTheme runs at the shell start) and the system preference `dark` for the
// prefers-color-scheme query, read through util.js's THEME_QUERY.
function themePage({ dark = false } = {}) {
  const p = page();
  const meta = p.doc.createElement('meta');
  meta.setAttribute('name', 'theme-color');
  p.doc.head.append(meta);
  run(p, `THEME_QUERY = { matches: ${dark}, addEventListener() {} };`);
  return p;
}

// Runs code in the page context and returns its value.
function run(p, code) {
  return vm.runInContext(code, p.ctx);
}

// The standard table: four tabs and two more entries.
const kTable = `[
  { id: 'overview', label: 'Przegląd', icon: 'overview', place: 'tab' },
  { id: 'list', label: 'Lista', icon: 'list', place: 'tab' },
  { id: 'settings', label: 'Ustawienia', icon: 'gear', place: 'tab', session: true },
  { id: 'network', label: 'Sieć', icon: 'plug', place: 'tab' },
  { id: 'system', label: 'System', icon: 'chip', place: 'more' },
  { id: 'log', label: 'Dziennik', icon: 'wrench', place: 'more' },
]`;

// The standard table with `log` as an advanced entry (0.22.0).
const kAdvancedTable = kTable.replace("id: 'log',", "id: 'log', advanced: true,");

// Defines kAdvancedTable with `hooks` (code text) and waits for the first route.
async function startAdvanced(p, hooks = '{ advancedMode: () => ({}) }') {
  await run(p, `defineSections(${kAdvancedTable}, ${hooks}); route();`);
  await tick();
}

// Ids of the entries of the side navigation of page `p`.
function sideIds(p) {
  return p.doc.querySelectorAll('#shell-nav .nav-link').map(a => a.getAttribute('data-id'));
}

// Waits for pending promise callbacks.
function tick() {
  return new Promise(resolve => setImmediate(resolve));
}

// Defines the standard table with `hooks` (code text) and waits for the first route.
async function start(p, hooks = '{}') {
  await run(p, `defineSections(${kTable}, ${hooks}); route();`);
  await tick();
}

// Ids of the sections not hidden.
function shownSections(p) {
  return p.doc.querySelectorAll('section').filter(s => !s.hidden).map(s => s.getAttribute('data-section'));
}

// Navigates to `hash` like a link and waits for the route.
async function go(p, hash) {
  p.doc.navigate(hash);
  await tick();
}

// A page with the standard table, logged out, and a change control counting its clicks.
async function lockedPage(loginResult) {
  const p = page();
  await start(p, `{ login: async pw => { lastPassword = pw; return ${loginResult}; } }`);
  run(p, "var lastPassword = ''; setAccess({ passwordSet: true, loggedIn: false });");
  const box = p.doc.createElement('div');
  box.className = 'needs-auth';
  const btn = p.doc.createElement('button');
  let clicks = 0;
  btn.addEventListener('click', () => { clicks += 1; });
  box.append(btn);
  p.doc.querySelector('section').append(box);
  return { p, btn, clicks: () => clicks };
}

// A text field inside the locked area of page `p`.
function lockedField(p) {
  const field = p.doc.createElement('input');
  field.type = 'text';
  p.doc.querySelector('.needs-auth').append(field);
  return field;
}

// Adds the #dlg confirmation dialog of the page skeleton (contract 12.2) to page `p`.
function addAskDialog(p) {
  const el = (tag, id, attrs = {}) => {
    const e = p.doc.createElement(tag);
    if (id) e.id = id;
    for (const [k, v] of Object.entries(attrs)) e.setAttribute(k, v);
    return e;
  };
  const dlg = el('dialog', 'dlg');
  const box = el('div', 'dlg-confirm');
  box.append(el('label', 'dlg-input-label'), el('input', 'dlg-input'));
  dlg.append(el('h2', 'dlg-title'), el('div', 'dlg-body'), box, el('button', '', { value: 'cancel' }),
    el('button', 'dlg-ok'));
  p.doc.body.append(dlg);
}

// A logged-out page whose fetch() answers the statuses of `statuses` in turn; returns { p, calls }.
async function fetchPage(statuses) {
  const { p } = await lockedPage(true);
  const calls = [];
  p.ctx.AbortController = AbortController;
  p.ctx.fetch = async (url, opts) => {
    const status = statuses[calls.length];
    calls.push({ url, opts });
    const body = status === 200 ? '{"ok":true}' : '{"error":"wymagane logowanie"}';
    return { ok: status === 200, status, text: async () => body, headers: { get: () => null } };
  };
  return { p, calls };
}

// Types `pw` into the login sheet and presses the login button.
async function submitLogin(p, pw) {
  p.doc.querySelector('#sheet-password').value = pw;
  p.doc.querySelector('button[data-action="login"]').click();
  await tick();
}

// The texts of the lockBar hook in the login bar tests.
const kLockBarHook = "lockBar: () => ({ title: 'Zmiana wymaga zalogowania', text: 'Bez logowania widzisz tylko " +
  "stan.', help: 'header.access' })";

// A page with the login bar hook, a password set and no session; `control` adds a locked button to the first section
// after the first route (as a product draws it).
async function lockBarPage(control = true) {
  const p = page();
  await start(p, `{ login: async () => true, ${kLockBarHook} }`);
  if (control) {
    const box = p.doc.createElement('div');
    box.className = 'needs-auth';
    box.append(p.doc.createElement('button'));
    p.doc.querySelector('section').append(box);
  }
  run(p, 'setAccess({ passwordSet: true, loggedIn: false });');
  return p;
}

// Names of the top-level functions of web/js/shell.js (every one is a global of the page).
function shellFunctions() {
  const src = fs.readFileSync(path.join(kRoot, 'web', 'js', 'shell.js'), 'utf8');
  return [...src.matchAll(/^(?:async )?function (\w+)\(/gm)].map(m => m[1]);
}

// Section 12.3 of docs/contract.md: { pub: names of the public block, internal: names of the "Internal" line }.
function contractFunctions() {
  const text = fs.readFileSync(path.join(kRoot, 'docs', 'contract.md'), 'utf8');
  const sec = text.slice(text.indexOf('### 12.3 '), text.indexOf('### 12.4 '));
  const block = sec.slice(sec.indexOf('```js'), sec.indexOf('```', sec.indexOf('```js') + 5));
  const pub = [...block.matchAll(/^(\w+)\(/gm)].map(m => m[1]);
  const line = sec.slice(sec.indexOf('Internal'), sec.indexOf('\n\n', sec.indexOf('Internal')));
  const internal = [...line.matchAll(/`(\w+)`/g)].map(m => m[1]);
  return { pub, internal };
}

// The standard table with navigation groups (0.35.0): settings and network in `cfg`, system and log in `diag`.
const kGroupTable = kTable.replace("id: 'settings',", "id: 'settings', group: 'cfg',")
  .replace("id: 'network',", "id: 'network', group: 'cfg',").replace("id: 'system',", "id: 'system', group: 'diag',")
  .replace("id: 'log',", "id: 'log', group: 'diag',");
// The navGroups hook of kGroupTable: cfg open by default, diag closed, an empty group never shown.
const kGroupHooks = "{ navGroups: () => [{ id: 'cfg', label: 'Konfiguracja', open: true }, " +
  "{ id: 'diag', label: 'Diagnostyka', open: false }, { id: 'empty', label: 'Pusta', open: true }] }";

// Defines `table` (default kGroupTable) with the navGroups hook and waits for the first route.
async function startGroups(p, table = kGroupTable, hooks = kGroupHooks) {
  await run(p, `defineSections(${table}, ${hooks}); route();`);
  await tick();
}

// The children of `el` as "tag.class:id" lines (a link by its data-id, a group by data-group).
function navShape(el) {
  return el.children.map(c => `${c.tagName.toLowerCase()}.${c.className}:` +
    (c.getAttribute('data-id') || c.getAttribute('data-group') || c.textContent));
}

// The group element `id` of the side navigation of page `p`.
function sideGroup(p, id) {
  return p.doc.querySelector(`#shell-nav details.nav-group[data-group="${id}"]`);
}

// Toggles group element `el` like a click on its summary (the browser fires toggle after the change).
function toggleGroup(el) {
  el.open = !el.open;
  el.dispatchEvent(new Event('toggle'));
}

const tests = {
  // Five tab entries are refused at load.
  five_tabs_throw() {
    const p = page();
    assert.throws(() => run(p, "defineSections(['a', 'b', 'c', 'd', 'e'].map(id => " +
      "({ id, label: id, icon: 'list', place: 'tab' })))"), /5 tab sections, at most 4/);
  },
  // An id outside ^[a-z][a-z0-9-]*$ is refused.
  bad_id_throws() {
    const p = page();
    assert.throws(() => run(p, "defineSections([{ id: 'Bad_id', label: 'x', icon: 'list', place: 'tab' }])"),
      /must match/);
  },
  // A repeated id is refused.
  duplicate_id_throws() {
    const p = page();
    assert.throws(() => run(p, "defineSections([{ id: 'a', label: 'x', icon: 'list', place: 'tab' }, " +
      "{ id: 'a', label: 'y', icon: 'list', place: 'more' }])"), /repeated/);
  },
  // An entry whose shown() is false is left out of both navigations; refreshSections brings it back.
  shown_false_left_out() {
    const p = page();
    run(p, "var netOn = false; defineSections([{ id: 'overview', label: 'P', icon: 'overview', place: 'tab' }, " +
      "{ id: 'network', label: 'S', icon: 'plug', place: 'tab', shown: () => netOn }]);");
    assert.deepStrictEqual(p.doc.querySelectorAll('#shell-nav a').map(a => a.getAttribute('data-id')),
      ['overview']);
    run(p, 'netOn = true; refreshSections();');
    assert.deepStrictEqual(p.doc.querySelectorAll('#shell-bar a').map(a => a.getAttribute('data-id')),
      ['overview', 'network']);
  },
  // An entry without its section in the page is left out with one console error.
  missing_section_reported_once() {
    const p = page(['overview']);
    run(p, "defineSections([{ id: 'overview', label: 'P', icon: 'overview', place: 'tab' }, " +
      "{ id: 'gone', label: 'G', icon: 'list', place: 'tab' }]); refreshSections();");
    assert.deepStrictEqual(p.errors, ['shell: no <section data-section="gone"> in the page']);
    assert.strictEqual(p.doc.querySelectorAll('#shell-nav a').length, 1);
  },
  // A known hash shows its section only, sets activeTab, the title and aria-current, focuses the heading.
  async known_hash_shows_section() {
    const p = page();
    await start(p);
    await go(p, '#list');
    assert.deepStrictEqual(shownSections(p), ['list']);
    assert.strictEqual(run(p, 'activeTab'), 'list');
    assert.strictEqual(p.doc.querySelector('#shell-title').textContent, 'Lista');
    assert.deepStrictEqual(p.doc.querySelectorAll('[aria-current]').map(a => a.getAttribute('data-id')),
      ['list', 'list']);
    const head = p.doc.querySelector('section[data-section="list"] h2');
    assert.strictEqual(p.doc.activeElement, head);
    assert.strictEqual(head.getAttribute('tabindex'), '-1');
  },
  // An unknown hash goes to the first entry and replaces the address.
  async unknown_hash_goes_to_first() {
    const p = page();
    await start(p);
    await go(p, '#nope');
    assert.deepStrictEqual(shownSections(p), ['overview']);
    assert.strictEqual(p.location.hash, '#overview');
  },
  // An empty hash goes to the first entry.
  async empty_hash_goes_to_first() {
    const p = page();
    await start(p);
    assert.deepStrictEqual(shownSections(p), ['overview']);
    assert.strictEqual(p.location.hash, '#overview');
  },
  // The part after "/" is passed to onShow and kept in the address.
  async hash_extra_part_passed() {
    const p = page();
    await start(p, '{ onShow: (id, prev, extra) => { shownWith = [id, prev, extra]; } }');
    run(p, 'var shownWith = null;');
    await go(p, '#list/abc');
    assert.deepStrictEqual(JSON.parse(run(p, 'JSON.stringify(shownWith)')), ['list', 'overview', 'abc']);
    assert.strictEqual(p.location.hash, '#list/abc');
  },
  // beforeLeave false keeps the section and puts the old address back.
  async before_leave_false_keeps() {
    const p = page();
    await start(p, '{ beforeLeave: () => false }');
    await go(p, '#list');
    assert.deepStrictEqual(shownSections(p), ['overview']);
    assert.strictEqual(p.location.hash, '#overview');
  },
  // beforeLeave as a Promise: false keeps, true leaves.
  async before_leave_promise() {
    const p = page();
    await start(p, '{ beforeLeave: (from, to) => Promise.resolve(to === "network") }');
    await go(p, '#list');
    assert.deepStrictEqual(shownSections(p), ['overview']);
    await go(p, '#network');
    assert.deepStrictEqual(shownSections(p), ['network']);
  },
  // "Więcej" is current while a more entry is on show.
  async more_current_for_more_entry() {
    const p = page();
    await start(p);
    await go(p, '#log');
    const more = p.doc.querySelector('#shell-bar button');
    assert.strictEqual(more.textContent, 'Więcej');
    assert.strictEqual(more.getAttribute('aria-current'), 'page');
    await go(p, '#list');
    assert.strictEqual(more.getAttribute('aria-current'), null);
  },
  // Without more entries there is no "Więcej" in the bar nor a legend in the side navigation.
  async no_more_without_more_entries() {
    const p = page();
    await run(p, "defineSections([{ id: 'overview', label: 'P', icon: 'overview', place: 'tab' }])");
    assert.strictEqual(p.doc.querySelector('#shell-bar button'), null);
    assert.strictEqual(p.doc.querySelector('.nav-legend'), null);
  },
  // "Więcej" opens the sheet with the more entries; choosing one closes it and shows that section.
  async more_sheet_lists_more_entries() {
    const p = page();
    await start(p);
    p.doc.querySelector('#shell-bar button').click();
    const sheet = p.doc.querySelector('#sheet');
    assert.ok(sheet.open);
    const links = p.doc.querySelectorAll('.sheet-link');
    assert.deepStrictEqual(links.map(a => a.getAttribute('data-id')), ['system', 'log']);
    links[1].click();
    await tick();
    assert.ok(!sheet.open);
    assert.deepStrictEqual(shownSections(p), ['log']);
  },
  // A sheet resolves the chosen action, Esc/Close resolves null, the focus goes back to the opener.
  async sheet_open_close_and_focus() {
    const p = page();
    await start(p);
    const opener = p.doc.createElement('button');
    p.doc.body.append(opener);
    opener.focus();
    const chosen = run(p, "openSheet({ title: 'T', body: ['x'], actions: [{ id: 'ok', label: 'OK' }] })");
    assert.strictEqual(p.doc.activeElement, p.doc.querySelector('button[data-action="ok"]'));
    p.doc.querySelector('button[data-action="ok"]').click();
    assert.strictEqual(await chosen, 'ok');
    assert.strictEqual(p.doc.activeElement, opener);
    const closed = run(p, "openSheet({ title: 'T' })");
    const close = p.doc.querySelector('.sheet-actions button');
    assert.strictEqual(close.textContent, 'Zamknij');
    close.click();
    assert.strictEqual(await closed, null);
  },
  // The first field gets the focus; a scrim click closes the sheet.
  async sheet_focus_field_and_scrim() {
    const p = page();
    await start(p);
    const input = p.doc.createElement('input');
    run(p, 'var f = null;');
    p.ctx.f = input;
    const done = run(p, "openSheet({ title: 'T', body: [f] })");
    assert.strictEqual(p.doc.activeElement, input);
    const sheet = p.doc.querySelector('#sheet');
    sheet.dispatchEvent(new Event('click', { bubbles: true }));
    assert.strictEqual(await done, null);
  },
  // A second sheet closes the first (which resolves null); only one is open.
  async second_sheet_closes_first() {
    const p = page();
    await start(p);
    const first = run(p, "openSheet({ title: 'A' })");
    run(p, "openSheet({ title: 'B' })");
    assert.strictEqual(await first, null);
    assert.strictEqual(p.doc.querySelectorAll('dialog').length, 1);
    assert.ok(p.doc.querySelector('#sheet').open);
    assert.strictEqual(p.doc.querySelector('#sheet-title').textContent, 'B');
  },
  // A tap without a session on a .needs-auth control opens the login sheet; after login the action runs once.
  async locked_tap_runs_after_login() {
    const { p, btn, clicks } = await lockedPage(true);
    btn.click();
    assert.strictEqual(clicks(), 0);
    assert.ok(p.doc.querySelector('#sheet').open);
    assert.strictEqual(p.doc.querySelector('#sheet-title').textContent, 'Zaloguj się');
    await submitLogin(p, 'secret-1');
    await tick();
    assert.strictEqual(run(p, 'lastPassword'), 'secret-1');
    assert.strictEqual(clicks(), 1);
    assert.strictEqual(p.doc.querySelector('#access-btn').textContent, 'Wyloguj');
  },
  // A checkbox switch in a locked area stays unchanged until the login, then toggles once.
  async locked_switch_toggles_after_login() {
    const { p } = await lockedPage(true);
    const sw = p.doc.createElement('input');
    sw.type = 'checkbox';
    sw.setAttribute('data-needs-auth', '');
    p.doc.querySelector('section').append(sw);
    sw.click();
    assert.strictEqual(sw.checked, false);
    await submitLogin(p, 'x');
    await tick();
    assert.strictEqual(sw.checked, true);
  },
  // Cancel runs nothing.
  async locked_cancel_runs_nothing() {
    const { p, btn, clicks } = await lockedPage(true);
    btn.click();
    p.doc.querySelector('button[data-action="cancel"]').click();
    await tick();
    assert.strictEqual(clicks(), 0);
    assert.ok(!p.doc.querySelector('#sheet').open);
  },
  // A refused login keeps the sheet with its error and runs nothing.
  async locked_refused_runs_nothing() {
    const { p, btn, clicks } = await lockedPage(false);
    btn.click();
    await submitLogin(p, 'wrong');
    assert.strictEqual(clicks(), 0);
    assert.ok(p.doc.querySelector('#sheet').open);
    assert.strictEqual(p.doc.querySelector('#sheet-password-err').textContent,
      'Nieprawidłowe hasło. Sprawdź je i spróbuj ponownie.');
  },
  // An .everyday control inside a locked area is never stopped.
  async everyday_never_stopped() {
    const { p, btn, clicks } = await lockedPage(true);
    btn.className = 'everyday';
    btn.click();
    assert.strictEqual(clicks(), 1);
    assert.ok(!p.doc.querySelector('#sheet') || !p.doc.querySelector('#sheet').open);
  },
  // A control marked [data-no-lock] or .no-lock inside a locked area is never stopped.
  async no_lock_never_stopped() {
    for (const mark of ['attr', 'class']) {
      const { p, btn, clicks } = await lockedPage(true);
      if (mark === 'attr') btn.setAttribute('data-no-lock', '');
      else btn.className = 'no-lock';
      btn.click();
      assert.strictEqual(clicks(), 1, mark);
      assert.strictEqual(p.doc.querySelector('#sheet'), null, mark);
    }
  },
  // A typing key in a locked text field without a session: login sheet; after login the field has the focus.
  async locked_field_focus_after_login() {
    const { p } = await lockedPage(true);
    const field = lockedField(p);
    field.focus();
    const ev = new Event('keydown', { bubbles: true, init: { key: 'a' } });
    field.dispatchEvent(ev);
    assert.ok(ev.defaultPrevented);
    assert.ok(p.doc.activeElement === p.doc.querySelector('#sheet-password'), 'focus in the sheet');
    assert.ok(p.doc.querySelector('#sheet').open);
    await submitLogin(p, 'x');
    await tick();
    assert.ok(p.doc.activeElement === field, 'focus on the field');
  },
  // A key typed into a locked field without a session is stopped; Tab passes; cancel leaves the focus off the field.
  async locked_field_typing_stopped() {
    const { p } = await lockedPage(true);
    const field = lockedField(p);
    let typed = 0;
    field.addEventListener('keydown', () => { typed += 1; });
    const tab = new Event('keydown', { bubbles: true, init: { key: 'Tab' } });
    field.dispatchEvent(tab);
    assert.strictEqual(typed, 1);
    assert.strictEqual(p.doc.querySelector('#sheet'), null);
    const key = new Event('keydown', { bubbles: true, init: { key: 'a' } });
    field.dispatchEvent(key);
    assert.ok(key.defaultPrevented);
    assert.strictEqual(typed, 1);
    p.doc.querySelector('button[data-action="cancel"]').click();
    await tick();
    assert.ok(p.doc.activeElement === field, 'focus back on the field');
  },
  // Focus moving into a locked field without a session opens no sheet and is not stopped (R04-04).
  async locked_field_focusin_no_sheet() {
    const { p } = await lockedPage(true);
    const field = lockedField(p);
    const ev = new Event('focusin', { bubbles: true });
    field.dispatchEvent(ev);
    assert.strictEqual(ev.defaultPrevented, false);
    assert.strictEqual(p.doc.querySelector('#sheet'), null);
    for (const key of ['ArrowDown', 'Home', 'Shift']) {
      field.dispatchEvent(new Event('keydown', { bubbles: true, init: { key } }));
      assert.strictEqual(p.doc.querySelector('#sheet'), null, key);
    }
  },
  // Cancelling the sheet of a locked field gives the focus to the element focused before the key (R04-04).
  async locked_field_cancel_focus_opener() {
    const { p } = await lockedPage(true);
    const field = lockedField(p);
    field.focus();
    field.dispatchEvent(new Event('keydown', { bubbles: true, init: { key: 'x' } }));
    assert.ok(p.doc.querySelector('#sheet').open);
    p.doc.querySelector('button[data-action="cancel"]').click();
    await tick();
    assert.ok(p.doc.activeElement === field);
  },
  // Enter in the password field runs exactly one login, also when pressed again while it runs (R04-01).
  async login_enter_key() {
    const p = page();
    await start(p, `{ login: pw => { calls += 1; return new Promise(r => { release = () => r(true); }); } }`);
    run(p, "var calls = 0; var release = null; setAccess({ passwordSet: true, loggedIn: false });");
    const done = run(p, 'openLogin()');
    const input = p.doc.querySelector('#sheet-password');
    input.value = 'x';
    const enter = new Event('keydown', { bubbles: true, init: { key: 'Enter' } });
    input.dispatchEvent(enter);
    assert.ok(enter.defaultPrevented);
    await tick();
    input.dispatchEvent(new Event('keydown', { bubbles: true, init: { key: 'Enter' } }));
    await tick();
    assert.strictEqual(run(p, 'calls'), 1);
    run(p, 'release()');
    assert.strictEqual(await done, true);
    assert.strictEqual(run(p, 'calls'), 1);
  },
  // While the login request runs the button is disabled and busy with "Logowanie…" and the field read-only; a refused
  // login puts both back and shows its error (0.11.0).
  async login_busy_state() {
    const p = page();
    await start(p, '{ login: pw => new Promise(r => { release = r; }) }');
    run(p, 'var release = null; setAccess({ passwordSet: true, loggedIn: false });');
    const done = run(p, 'openLogin()');
    const btn = p.doc.querySelector('button[data-action="login"]');
    const input = p.doc.querySelector('#sheet-password');
    await submitLogin(p, 'zle');
    assert.deepStrictEqual([btn.disabled, btn.classList.contains('busy'), btn.textContent, input.readOnly,
      btn.getAttribute('aria-busy')], [true, true, 'Logowanie…', true, 'true']);
    run(p, 'release(false)');
    await tick();
    assert.deepStrictEqual([btn.disabled, btn.classList.contains('busy'), btn.textContent, input.readOnly,
      btn.getAttribute('aria-busy')], [false, false, 'Zaloguj się', false, null]);
    assert.strictEqual(p.doc.querySelector('#sheet-password-err').textContent,
      'Nieprawidłowe hasło. Sprawdź je i spróbuj ponownie.');
    assert.ok(p.doc.querySelector('#sheet').open);
    p.doc.querySelector('button[data-action="cancel"]').click();
    assert.strictEqual(await done, false);
  },
  // Without the lockBar hook the shell makes no login bar.
  async lockbar_absent_without_hook() {
    const { p } = await lockedPage(true);
    run(p, 'refreshLockBar();');
    assert.strictEqual(p.doc.querySelector('#shell-lockbar'), null);
  },
  // Without a session and with a locked control on show the bar shows the hook's texts, the lock icon and the login
  // button with the help key, as a note at the end of main.
  async lockbar_shown_without_session() {
    const p = await lockBarPage();
    const bar = p.doc.querySelector('#shell-lockbar');
    assert.strictEqual(bar.hidden, false);
    assert.strictEqual(bar.getAttribute('role'), 'note');
    assert.strictEqual(bar.parentNode, p.doc.querySelector('main'));
    assert.ok(bar.querySelector('svg.icon'));
    assert.strictEqual(bar.querySelector('b').textContent, 'Zmiana wymaga zalogowania');
    assert.strictEqual(bar.querySelector('.lockbar-sub').textContent, 'Bez logowania widzisz tylko stan.');
    const btn = bar.querySelector('button');
    assert.deepStrictEqual([btn.textContent, btn.getAttribute('data-help')], ['Zaloguj się', 'header.access']);
  },
  // With a session the bar is hidden.
  async lockbar_hidden_with_session() {
    const p = await lockBarPage();
    run(p, 'setAccess({ passwordSet: true, loggedIn: true });');
    assert.strictEqual(p.doc.querySelector('#shell-lockbar').hidden, true);
  },
  // A section without a locked control (or only exempt or hidden ones) hides the bar; another section with one shows
  // it after the route.
  async lockbar_hidden_without_locked_controls() {
    const p = await lockBarPage(false);
    const bar = p.doc.querySelector('#shell-lockbar');
    assert.strictEqual(bar.hidden, true);
    const box = p.doc.createElement('div');
    box.className = 'needs-auth';
    const everyday = p.doc.createElement('button');
    everyday.className = 'everyday';
    const gone = p.doc.createElement('div');
    gone.hidden = true;
    gone.append(p.doc.createElement('button'));
    box.append(everyday, gone);
    p.doc.querySelector('section').append(box);
    run(p, 'refreshLockBar();');
    assert.strictEqual(bar.hidden, true);
    const other = p.doc.createElement('input');
    other.setAttribute('data-needs-auth', '');
    p.doc.querySelector('section[data-section="list"]').append(other);
    run(p, 'refreshLockBar();');
    assert.strictEqual(bar.hidden, true);
    await go(p, '#list');
    assert.strictEqual(bar.hidden, false);
  },
  // The bar's button opens the login sheet; after the login the bar is hidden.
  async lockbar_button_opens_login() {
    const p = await lockBarPage();
    const bar = p.doc.querySelector('#shell-lockbar');
    bar.querySelector('button').click();
    assert.ok(p.doc.querySelector('#sheet').open);
    assert.ok(p.doc.querySelector('#sheet-password'));
    await submitLogin(p, 'dobre');
    assert.strictEqual(bar.hidden, true);
  },
  // A save bar with pending changes on show hides the login bar; it comes back when the changes are gone.
  async lockbar_hidden_with_pending_savebar() {
    const p = await lockBarPage();
    const bar = p.doc.querySelector('#shell-lockbar');
    const save = run(p, 'saveBar({ onSave: async () => true, onCancel() {} })');
    p.doc.querySelector('section').append(save.el);
    save.setDirty(true);
    assert.strictEqual(bar.hidden, true);
    save.setDirty(false);
    assert.strictEqual(bar.hidden, false);
  },
  // A stale close event of a replaced sheet does not resolve the sheet now on show; closing it resolves once (R04-02).
  async replaced_sheet_stale_close() {
    const { p } = await lockedPage(true);
    const first = run(p, "openSheet({ title: 'A' })");
    const login = run(p, 'openLogin()');
    assert.strictEqual(await first, null);
    let settled = 0;
    login.then(() => { settled += 1; });
    p.doc.querySelector('#sheet').dispatchEvent(new Event('close'));
    await tick();
    assert.strictEqual(settled, 0);
    assert.ok(p.doc.querySelector('#sheet').open);
    p.doc.querySelector('button[data-action="cancel"]').click();
    await tick();
    p.doc.querySelector('#sheet').dispatchEvent(new Event('close'));
    await tick();
    assert.strictEqual(settled, 1);
    assert.strictEqual(await login, false);
  },
  // ask() is serial: a second call shows its texts only after the first closed; each OK answers its own call (R04-14).
  async ask_is_serial() {
    const p = page();
    await start(p);
    addAskDialog(p);
    const answers = [];
    const a = run(p, "ask({ title: 'A' })").then(v => answers.push(['A', v]));
    const b = run(p, "ask({ title: 'B' })").then(v => answers.push(['B', v]));
    await tick();
    assert.strictEqual(p.doc.querySelector('#dlg-title').textContent, 'A');
    p.doc.querySelector('#dlg').close('ok');
    await a;
    await tick();
    assert.deepStrictEqual(answers, [['A', true]]);
    assert.strictEqual(p.doc.querySelector('#dlg-title').textContent, 'B');
    assert.ok(p.doc.querySelector('#dlg').open);
    p.doc.querySelector('#dlg').close('cancel');
    await b;
    assert.deepStrictEqual(answers, [['A', true], ['B', false]]);
  },
  // ask() without `ok` labels its button with page text askConfirm, or askClose without Cancel; a given `ok` wins
  // (0.37.0, no generic "OK").
  async ask_default_labels() {
    const p = page();
    await start(p);
    addAskDialog(p);
    const label = () => p.doc.querySelector('#dlg-ok').textContent;
    const a = run(p, "ask({ title: 'A' })");
    await tick();
    assert.strictEqual(label(), 'Potwierdź');
    p.doc.querySelector('#dlg').close('ok');
    await a;
    const b = run(p, "ask({ title: 'B', cancel: false })");
    await tick();
    assert.strictEqual(label(), 'Zamknij');
    p.doc.querySelector('#dlg').close('ok');
    await b;
    run(p, "setPageTexts({ askClose: 'Close' })");
    const c = run(p, "ask({ title: 'C', cancel: false })");
    await tick();
    assert.strictEqual(label(), 'Close');
    p.doc.querySelector('#dlg').close('ok');
    await c;
    const d = run(p, "ask({ title: 'D', ok: 'Usuń' })");
    await tick();
    assert.strictEqual(label(), 'Usuń');
    p.doc.querySelector('#dlg').close('ok');
    await d;
  },
  // A tap on a toast removes it and reaches no save bar button; a pending save bar marks <html> (R04-39).
  async toast_tap_closes() {
    const p = page();
    await start(p);
    const box = p.doc.createElement('div');
    box.id = 'toasts';
    p.doc.body.append(box);
    let saved = 0;
    const bar = run(p, 'saveBar({ onSave: async () => true })');
    bar.el.addEventListener('click', () => { saved += 1; });
    p.doc.body.append(bar.el);
    bar.setDirty(true);
    assert.ok(p.doc.documentElement.classList.contains('savebar-shown'));
    run(p, "toast('Zapisano')");
    p.doc.querySelector('.toast').click();
    assert.strictEqual(p.doc.querySelector('.toast'), null);
    assert.strictEqual(saved, 0);
    bar.setDirty(false);
    assert.strictEqual(p.doc.documentElement.classList.contains('savebar-shown'), false);
  },
  // A throwing or rejecting beforeLeave keeps the section and puts the old address back, logged (R04-31).
  async route_leave_hook_throws() {
    for (const hook of ['() => { throw new Error(\'x\'); }', '() => Promise.reject(new Error(\'x\'))']) {
      const p = page();
      await start(p, `{ beforeLeave: ${hook} }`);
      await go(p, '#list');
      assert.deepStrictEqual(shownSections(p), ['overview'], hook);
      assert.strictEqual(p.location.hash, '#overview', hook);
      assert.strictEqual(p.errors.length, 1, hook);
    }
  },
  // openLogin() resolves true after a login, false on cancel; concurrent callers share one sheet.
  async open_login_promise() {
    const { p } = await lockedPage(true);
    const a = run(p, 'openLogin()');
    const b = run(p, 'openLogin()');
    assert.strictEqual(a, b);
    await submitLogin(p, 'x');
    assert.strictEqual(await a, true);
    run(p, 'setAccess({ passwordSet: true, loggedIn: false });');
    const c = run(p, 'openLogin()');
    p.doc.querySelector('button[data-action="cancel"]').click();
    assert.strictEqual(await c, false);
  },
  // A state change answered 401 opens the login sheet and is sent once more after the login.
  async api_401_login_retry_once() {
    const { p, calls } = await fetchPage([401, 200]);
    const done = run(p, "api('/api/x', { method: 'POST', body: {} })");
    await tick();
    assert.ok(p.doc.querySelector('#sheet').open);
    await submitLogin(p, 'x');
    assert.strictEqual(JSON.stringify(await done), '{"ok":true}');
    assert.strictEqual(calls.length, 2);
  },
  // A cancelled login rejects the request with its 401 error.
  async api_401_cancel_rejects() {
    const { p, calls } = await fetchPage([401, 200]);
    const done = run(p, "api('/api/x', { method: 'POST', body: {} })");
    await tick();
    p.doc.querySelector('button[data-action="cancel"]').click();
    await assert.rejects(done, e => e.status === 401);
    assert.strictEqual(calls.length, 1);
  },
  // A second 401 after the login rejects; no second sheet, no loop.
  async api_second_401_rejects() {
    const { p, calls } = await fetchPage([401, 401, 200]);
    const done = run(p, "api('/api/x', { method: 'POST', body: {} })");
    await tick();
    const rejected = assert.rejects(done, e => e.status === 401);
    await submitLogin(p, 'x');
    await rejected;
    assert.strictEqual(calls.length, 2);
    assert.ok(!p.doc.querySelector('#sheet').open);
  },
  // A login hook that uses api() itself: the save waits outside the queue, the login runs, the save is retried.
  async api_401_login_hook_uses_api() {
    const { p, calls } = await fetchPage([401, 200, 200]);
    run(p, "defineSections([], { login: async pw => { await api('/api/login'," +
      " { method: 'POST', body: { password: pw }, password: '' }); return true; } });");
    const done = run(p, "api('/api/save', { method: 'POST', body: {} })");
    await tick();
    assert.ok(p.doc.querySelector('#sheet').open);
    await submitLogin(p, 'x');
    await tick();
    assert.strictEqual(JSON.stringify(await done), '{"ok":true}');
    assert.deepStrictEqual(calls.map(c => c.url), ['/api/save', '/api/login', '/api/save']);
  },
  // A status read queued while the login sheet is open is not blocked by the waiting save.
  async api_get_not_blocked_by_open_sheet() {
    const { p, calls } = await fetchPage([401, 200, 200]);
    const save = run(p, "api('/api/save', { method: 'POST', body: {} })");
    await tick();
    assert.ok(p.doc.querySelector('#sheet').open);
    const status = run(p, "api('/api/status')");
    assert.strictEqual(JSON.stringify(await status), '{"ok":true}');
    await submitLogin(p, 'x');
    assert.strictEqual(JSON.stringify(await save), '{"ok":true}');
    assert.deepStrictEqual(calls.map(c => c.url), ['/api/save', '/api/status', '/api/save']);
  },
  // Cancel with an api() login hook rejects with 401 and leaves the queue usable.
  async api_401_cancel_with_api_hook_queue_usable() {
    const { p, calls } = await fetchPage([401, 200]);
    run(p, "defineSections([], { login: async pw => { await api('/api/login'," +
      " { method: 'POST', body: { password: pw }, password: '' }); return true; } });");
    const done = run(p, "api('/api/save', { method: 'POST', body: {} })");
    await tick();
    p.doc.querySelector('button[data-action="cancel"]').click();
    await assert.rejects(done, e => e.status === 401);
    assert.strictEqual(JSON.stringify(await run(p, "api('/api/status')")), '{"ok":true}');
    assert.deepStrictEqual(calls.map(c => c.url), ['/api/save', '/api/status']);
  },
  // A GET answered 401 opens no sheet.
  async api_get_401_no_sheet() {
    const { p, calls } = await fetchPage([401]);
    await assert.rejects(run(p, "api('/api/x')"), e => e.status === 401);
    assert.strictEqual(calls.length, 1);
    assert.strictEqual(p.doc.querySelector('#sheet'), null);
  },
  // setBadge() puts the count on the tab, the side entry and the aria-label; null removes it.
  async badge_on_tab_and_side() {
    const p = page();
    await start(p);
    run(p, "setBadge('list', 3)");
    const links = p.doc.querySelectorAll('.nav-link[data-id="list"]');
    assert.strictEqual(links.length, 2);
    for (const a of links) {
      assert.strictEqual(a.querySelector('.badge').textContent, '3');
      assert.strictEqual(a.getAttribute('aria-label'), 'Lista (3)');
    }
    run(p, "setBadge('list', 150)");
    assert.strictEqual(links[0].querySelector('.badge').textContent, '99+');
    run(p, "setBadge('list', null)");
    for (const a of links) {
      assert.strictEqual(a.querySelector('.badge'), null);
      assert.strictEqual(a.getAttribute('aria-label'), null);
    }
  },
  // A badge of a "more" entry: a dot on the "Więcej" button, the count in its sheet row; kept over a redraw.
  async badge_on_more() {
    const p = page();
    await start(p);
    run(p, "setBadge('log', 2)");
    const more = p.doc.querySelector('#shell-bar .bar-more');
    assert.ok(more.classList.contains('has-badge'));
    assert.strictEqual(more.getAttribute('aria-label'), 'Więcej (nowe)');
    run(p, 'refreshSections()');
    assert.ok(p.doc.querySelector('#shell-bar .bar-more').classList.contains('has-badge'));
    more.click();
    const row = p.doc.querySelector('.sheet-link[data-id="log"]');
    assert.strictEqual(row.querySelector('.badge').textContent, '2');
    run(p, "setBadge('log', 0)");
    assert.ok(!p.doc.querySelector('#shell-bar .bar-more').classList.contains('has-badge'));
    assert.strictEqual(row.querySelector('.badge'), null);
  },
  // The skip link (#content) focuses main#content and keeps the section on show.
  async skip_link_focuses_content() {
    const p = page();
    p.doc.querySelector('main').id = 'content';
    await start(p);
    await go(p, '#list');
    await go(p, '#content');
    assert.deepStrictEqual(shownSections(p), ['list']);
    assert.ok(p.doc.activeElement === p.doc.querySelector('main'), 'focus on main');
    assert.strictEqual(p.location.hash, '#content');
  },
  // With a session nothing is stopped and no sheet opens.
  async session_no_sheet() {
    const { p, btn, clicks } = await lockedPage(true);
    run(p, 'setAccess({ passwordSet: true, loggedIn: true });');
    btn.click();
    assert.strictEqual(clicks(), 1);
    assert.strictEqual(p.doc.querySelector('#sheet'), null);
  },
  // The header shows the access state and one button with the right text.
  async header_access_state() {
    const p = page();
    await start(p);
    run(p, 'setAccess({ passwordSet: true, loggedIn: false });');
    assert.strictEqual(p.doc.querySelector('#access-btn').textContent, 'Zaloguj się');
    assert.strictEqual(p.doc.querySelector('#access-state').textContent, 'Tylko podgląd');
    run(p, 'setAccess({ passwordSet: true, loggedIn: true });');
    assert.strictEqual(p.doc.querySelector('#access-btn').textContent, 'Wyloguj');
    assert.strictEqual(p.doc.querySelectorAll('#shell-head button').length, 2);
  },
  // setAccess({setup: true}) marks the root for the setup screen; a later call without it clears the mark.
  async setup_state_marks_root() {
    const p = page();
    await start(p);
    const root = p.doc.documentElement;
    run(p, 'setAccess({ passwordSet: false, loggedIn: false, setup: true });');
    assert.strictEqual(root.hasAttribute('data-shell-setup'), true);
    run(p, 'setAccess({ passwordSet: true, loggedIn: true, setup: false });');
    assert.strictEqual(root.hasAttribute('data-shell-setup'), false);
  },
  // A caller that omits `setup` gets no setup mark and the header as before.
  async setup_omitted_unchanged() {
    const p = page();
    await start(p);
    run(p, 'setAccess({ passwordSet: true, loggedIn: true, setup: true });');
    run(p, 'setAccess({ passwordSet: false, loggedIn: false });');
    assert.strictEqual(p.doc.documentElement.hasAttribute('data-shell-setup'), false);
    assert.strictEqual(p.doc.querySelector('#access-btn').textContent, 'Zaloguj się');
    assert.strictEqual(p.doc.querySelector('#access-state').textContent, 'Tylko podgląd');
  },
  // Before the first setAccess() (GET /api/auth not answered yet) the root carries no setup mark.
  async setup_wait_state_unchanged() {
    const p = page();
    await start(p);
    assert.strictEqual(p.doc.documentElement.hasAttribute('data-shell-setup'), false);
  },
  // A setAccess({setup: true}) made before startShell() survives the shell start.
  async setup_before_start_kept() {
    const p = page();
    run(p, 'setAccess({ passwordSet: false, loggedIn: false, setup: true });');
    await start(p);
    assert.strictEqual(p.doc.documentElement.hasAttribute('data-shell-setup'), true);
  },
  // In the setup state main drops the side navigation margin and the bottom bar padding.
  setup_css_main_room() {
    const css = fs.readFileSync(path.join(kRoot, 'web', 'platform.css'), 'utf8');
    const rule = css.match(/:root\[data-shell-setup\] main \{([^}]*)\}/);
    assert.ok(rule, 'setup main rule present');
    assert.strictEqual(rule[1].trim(), 'margin-left: 0; padding-bottom: calc(var(--safe-b) + var(--s5));');
  },
  // platform.css hides exactly the navigation, the bottom bar and the access text and button in the setup state.
  setup_css_hides_shell_parts() {
    const css = fs.readFileSync(path.join(kRoot, 'web', 'platform.css'), 'utf8');
    const rule = css.match(/((?::root\[data-shell-setup\] [^,{]+,?\s*)+)\{\s*display: none;\s*\}/);
    assert.ok(rule, 'setup rule present');
    const sel = rule[1].split(',').map(x => x.trim()).filter(Boolean);
    assert.deepStrictEqual(sel, [':root[data-shell-setup] #shell-nav', ':root[data-shell-setup] #shell-bar',
      ':root[data-shell-setup] #access-state', ':root[data-shell-setup] #access-btn']);
  },
  // Without a stored choice the theme is dark; the button goes dark → light → auto → dark.
  async theme_dark_by_default() {
    const p = page();
    assert.strictEqual(run(p, 'currentTheme()'), 'dark');
    await start(p);
    const btn = p.doc.querySelector('#theme');
    const meta = p.doc.createElement('meta');
    meta.setAttribute('name', 'theme-color');
    p.doc.head.append(meta);
    btn.click();
    assert.strictEqual(run(p, 'currentTheme()'), 'light');
    assert.strictEqual(p.store.get('theme'), 'light');
    btn.click();
    assert.strictEqual(run(p, 'currentTheme()'), 'auto');
    btn.click();
    assert.strictEqual(run(p, 'currentTheme()'), 'dark');
    assert.strictEqual(p.store.has('theme'), false);
    assert.strictEqual(p.doc.querySelector('#theme .lbl').textContent, 'Motyw: ciemny');
  },
  // With the themeSheet hook the button is an icon (no .lbl) that opens a sheet of six radios (crystal since 0.37.0)
  // with the hook's help.
  async theme_sheet_opens_with_six_modes() {
    const p = themePage();
    await run(p, `defineSections(${kTable}, { themeSheet: () => ({ help: 'nav.theme' }) }); route();`);
    const btn = p.doc.querySelector('#theme');
    assert.strictEqual(p.doc.querySelector('#theme .lbl'), null);
    assert.strictEqual(btn.getAttribute('aria-label'), 'Motyw: ciemny');
    btn.click();
    assert.strictEqual(p.doc.querySelector('#sheet-title').textContent, 'Motyw');
    const radios = p.doc.querySelectorAll('#sheet input[type="radio"]');
    assert.deepStrictEqual(radios.map(r => r.getAttribute('value')), ['auto', 'light', 'dark', 'graphite', 'ink',
      'crystal']);
    assert.deepStrictEqual(radios.map(r => r.checked), [false, false, true, false, false, false]);
    assert.strictEqual(p.doc.querySelector('#sheet legend').getAttribute('data-help'), 'nav.theme');
    assert.deepStrictEqual(p.doc.querySelectorAll('#sheet .theme-desc').map(d => d.textContent),
      ['Jasny lub ciemny, jak w systemie', 'Jasne tło', 'Ciemne tło, niebieski akcent',
        'Ciemny i ciepły, kolor tylko dla stanów', 'Jasny papier i linie tuszu',
        'Jasne, przejrzyste listy i zaokrąglone kontrolki']);
  },
  // Each mode chosen in the sheet applies at once: stored value (dark none) and data-theme; auto follows the system.
  async theme_sheet_choice_applies_and_stores() {
    const want = { light: ['light', 'light'], graphite: ['graphite', 'graphite'], ink: ['ink', 'ink'],
      crystal: ['crystal', 'crystal'], auto: ['auto', 'dark'], dark: [null, 'dark'] };
    for (const [mode, [stored, theme]] of Object.entries(want)) {
      const p = themePage({ dark: true });
      await run(p, `defineSections(${kTable}, { themeSheet: () => ({}) }); route();`);
      p.doc.querySelector('#theme').click();
      const box = p.doc.querySelector(`#theme-${mode}`);
      box.checked = true;
      box.dispatchEvent(new Event('change', { bubbles: true }));
      assert.strictEqual(p.store.get('theme') ?? null, stored, mode);
      assert.strictEqual(p.doc.documentElement.dataset.theme, theme, mode);
      assert.strictEqual(p.doc.documentElement.dataset.themeMode, mode, mode);
    }
  },
  // Auto follows the media query: light without a dark system preference.
  async theme_auto_follows_the_system() {
    const p = themePage({ dark: false });
    await start(p);
    run(p, "applyTheme('auto')");
    assert.strictEqual(p.doc.documentElement.dataset.theme, 'light');
  },
  // A stored graphite, ink or crystal (set by the head script as data-theme-mode) starts in that theme; an unknown one
  // is dark.
  async theme_stored_modes_start() {
    for (const [mode, want] of [['graphite', 'graphite'], ['ink', 'ink'], ['crystal', 'crystal'], ['sepia', 'dark']]) {
      const p = themePage();
      p.doc.documentElement.dataset.themeMode = mode;
      await start(p);
      assert.strictEqual(run(p, 'currentTheme()'), want, mode);
      assert.strictEqual(p.doc.documentElement.dataset.theme, want, mode);
    }
  },
  // Without the hook a stored graphite still applies, but the button's cycle goes to light.
  async theme_cycle_from_graphite_goes_light() {
    const p = themePage();
    p.doc.documentElement.dataset.themeMode = 'graphite';
    await start(p);
    assert.strictEqual(p.doc.documentElement.dataset.theme, 'graphite');
    p.doc.querySelector('#theme').click();
    assert.strictEqual(run(p, 'currentTheme()'), 'light');
    assert.strictEqual(p.store.get('theme'), 'light');
    assert.strictEqual(p.doc.querySelector('#sheet'), null);
  },
  // Without the hook a stored crystal applies and the button's cycle goes to light (0.37.0).
  async theme_cycle_from_crystal_goes_light() {
    const p = themePage();
    p.doc.documentElement.dataset.themeMode = 'crystal';
    await start(p);
    assert.strictEqual(p.doc.documentElement.dataset.theme, 'crystal');
    p.doc.querySelector('#theme').click();
    assert.strictEqual(run(p, 'currentTheme()'), 'light');
    assert.strictEqual(p.store.get('theme'), 'light');
  },
  // The save bar shows on change, Save hides it and toasts "Zapisano", Cancel hides it.
  async savebar_flow() {
    const p = page();
    const toasts = p.doc.createElement('div');
    toasts.id = 'toasts';
    p.doc.body.append(toasts);
    run(p, 'var bar = saveBar({ onSave: async () => true, onCancel: () => { cancelled = true; } }); ' +
      'var cancelled = false; document.body.append(bar.el); bar.setDirty(true);');
    const el = p.doc.querySelector('.savebar');
    assert.strictEqual(el.hidden, false);
    assert.strictEqual(p.doc.querySelector('.savebar-text').firstElementChild.textContent, 'Niezapisane zmiany');
    p.doc.querySelector('.savebar .primary').click();
    await tick();
    assert.strictEqual(el.hidden, true);
    assert.strictEqual(toasts.textContent, 'Zapisano');
    run(p, 'bar.setDirty(true);');
    p.doc.querySelectorAll('.savebar button')[0].click();
    assert.strictEqual(el.hidden, true);
    assert.strictEqual(run(p, 'cancelled'), true);
  },
  // setDirty lists the changed fields and the restart note; without them, and after Save, both lines are hidden.
  async savebar_changed_and_restart() {
    const p = page();
    const toasts = p.doc.createElement('div');
    toasts.id = 'toasts';
    p.doc.body.append(toasts);
    run(p, 'var bar = saveBar({ onSave: async () => true }); document.body.append(bar.el);');
    const [list, note] = p.doc.querySelectorAll('.savebar-detail');
    run(p, "bar.setDirty(true, { changed: ['Nazwa', 'Port'], restart: true });");
    assert.strictEqual(list.hidden, false);
    assert.strictEqual(list.textContent, 'Zmienione: Nazwa, Port');
    assert.strictEqual(note.hidden, false);
    assert.strictEqual(note.textContent, 'Zmiana zadziała po ponownym uruchomieniu.');
    run(p, 'bar.setDirty(true);');
    assert.strictEqual(list.hidden, true);
    assert.strictEqual(note.hidden, true);
    run(p, "bar.setDirty(true, { changed: ['Nazwa'] });");
    p.doc.querySelector('.savebar .primary').click();
    await tick();
    assert.strictEqual(p.doc.querySelector('.savebar').hidden, true);
    assert.strictEqual(list.hidden, true);
  },
  // With a form id Save is that form's submit button; a submit runs onSave once and is not sent by the browser.
  async savebar_form_submit() {
    const p = page();
    const toasts = p.doc.createElement('div');
    toasts.id = 'toasts';
    p.doc.body.append(toasts);
    const form = p.doc.createElement('form');
    form.id = 'f1';
    p.doc.body.append(form);
    run(p, "var saves = 0; var bar = saveBar({ form: 'f1', onSave: async () => { saves += 1; return true; } }); " +
      'document.body.append(bar.el); bar.setDirty(true);');
    const save = p.doc.querySelector('.savebar .primary');
    assert.strictEqual(save.getAttribute('type'), 'submit');
    assert.strictEqual(save.getAttribute('form'), 'f1');
    assert.strictEqual(save.textContent, 'Zapisz');
    const ev = new Event('submit', { bubbles: true, cancelable: true });
    form.dispatchEvent(ev);
    await tick();
    assert.strictEqual(ev.defaultPrevented, true);
    assert.strictEqual(run(p, 'saves'), 1);
    assert.strictEqual(p.doc.querySelector('.savebar').hidden, true);
  },
  // With restart the save button reads "Zapisz i uruchom ponownie"; without it, and after Save, "Zapisz" again.
  async savebar_restart_label() {
    const p = page();
    const toasts = p.doc.createElement('div');
    toasts.id = 'toasts';
    p.doc.body.append(toasts);
    run(p, 'var bar = saveBar({ onSave: async () => true }); document.body.append(bar.el);');
    const save = p.doc.querySelector('.savebar .primary');
    run(p, 'bar.setDirty(true, { restart: true });');
    assert.strictEqual(save.textContent, 'Zapisz i uruchom ponownie');
    run(p, 'bar.setDirty(true);');
    assert.strictEqual(save.textContent, 'Zapisz');
    run(p, 'bar.setDirty(true, { restart: true });');
    save.click();
    await tick();
    assert.strictEqual(save.textContent, 'Zapisz');
  },
  // Without onCancel the bar has no Cancel button; with it, Cancel comes before Save.
  savebar_cancel_optional() {
    const p = page();
    run(p, 'var a = saveBar({ onSave: async () => true }); var b = saveBar({ onSave: async () => true, ' +
      'onCancel: () => {} }); document.body.append(a.el, b.el);');
    const [a, b] = p.doc.querySelectorAll('.savebar');
    assert.strictEqual(a.querySelectorAll('button').length, 1);
    assert.strictEqual(b.querySelectorAll('button').length, 2);
    assert.strictEqual(b.querySelectorAll('button')[0].textContent, 'Anuluj');
  },
  // The help element sits in the text row after the detail lines.
  savebar_help_slot() {
    const p = page();
    run(p, "var hb = document.createElement('button'); hb.className = 'quiet'; hb.setAttribute('data-no-lock', ''); " +
      "hb.textContent = '?'; var bar = saveBar({ onSave: async () => true, help: hb }); document.body.append(bar.el);");
    const text = p.doc.querySelector('.savebar-text');
    const kids = text.children;
    assert.strictEqual(kids[kids.length - 1].textContent, '?');
    assert.strictEqual(kids[kids.length - 1].hasAttribute('data-no-lock'), true);
  },
  // A status bar stays visible at rest with its status line; pending changes hide the line, Save brings it back.
  async savebar_status_line() {
    const p = page();
    const toasts = p.doc.createElement('div');
    toasts.id = 'toasts';
    p.doc.body.append(toasts);
    run(p, 'var bar = saveBar({ onSave: async () => true, status: true, stickyWhenDirty: true }); ' +
      'document.body.append(bar.el);');
    const el = p.doc.querySelector('.savebar');
    const line = p.doc.querySelector('.savebar-status');
    const save = p.doc.querySelector('.savebar .primary');
    assert.strictEqual(el.hidden, false);
    assert.strictEqual(el.classList.contains('sticky-dirty'), true);
    assert.strictEqual(el.classList.contains('dirty'), false);
    assert.strictEqual(line.hidden, true);
    assert.strictEqual(save.hidden, true);
    run(p, "bar.setStatus('Zapisano o 12:00', 'ok');");
    assert.strictEqual(line.hidden, false);
    assert.strictEqual(line.textContent, 'Zapisano o 12:00');
    assert.strictEqual(line.className, 'savebar-status ok');
    run(p, 'bar.setDirty(true);');
    assert.strictEqual(el.classList.contains('dirty'), true);
    assert.strictEqual(line.hidden, true);
    assert.strictEqual(save.hidden, false);
    save.click();
    await tick();
    assert.strictEqual(el.hidden, false);
    assert.strictEqual(el.classList.contains('dirty'), false);
    assert.strictEqual(line.hidden, false);
    run(p, "bar.setStatus('');");
    assert.strictEqual(line.hidden, true);
    assert.strictEqual(line.className, 'savebar-status');
  },
  // Without the status option setStatus changes nothing and the resting bar stays hidden.
  savebar_status_off() {
    const p = page();
    run(p, "var bar = saveBar({ onSave: async () => true }); document.body.append(bar.el); bar.setStatus('x', 'err');");
    assert.strictEqual(p.doc.querySelector('.savebar').hidden, true);
    assert.strictEqual(p.doc.querySelector('.savebar-status').textContent, '');
  },
  // The desktop side navigation names its rest group with shellNavRest; the tab bar and its sheet keep "Więcej".
  async side_nav_rest_legend() {
    const p = page();
    await start(p);
    assert.strictEqual(p.doc.querySelector('#shell-nav .nav-legend').textContent, 'Ustawienia i diagnostyka');
    assert.strictEqual(p.doc.querySelector('#shell-bar .bar-more').textContent, 'Więcej');
    run(p, "setPageTexts({ shellNavRest: 'Konfiguracja' }); refreshSections();");
    assert.strictEqual(p.doc.querySelector('#shell-nav .nav-legend').textContent, 'Konfiguracja');
  },
  // The first route after load moves no focus (skip link first); a later section change focuses the heading with
  // the no-ring mark, which goes when the heading loses the focus.
  async first_route_keeps_focus() {
    const p = page();
    await start(p);
    assert.strictEqual(p.doc.activeElement, p.doc.body);
    await go(p, '#list');
    const head = p.doc.querySelector('section[data-section="list"] h2');
    assert.strictEqual(p.doc.activeElement, head);
    assert.strictEqual(head.getAttribute('data-shell-focus'), '');
    head.dispatchEvent(new Event('blur'));
    assert.strictEqual(head.getAttribute('data-shell-focus'), null);
  },
  // The header access text: "Tylko podgląd" without a session, "Administrator" with one.
  async access_words() {
    const p = page();
    await start(p);
    run(p, 'setAccess({ passwordSet: true, loggedIn: false });');
    assert.strictEqual(p.doc.querySelector('#access-state').textContent, 'Tylko podgląd');
    run(p, 'setAccess({ passwordSet: true, loggedIn: true });');
    assert.strictEqual(p.doc.querySelector('#access-state').textContent, 'Administrator');
    assert.strictEqual(p.doc.querySelector('#access-btn').textContent, 'Wyloguj');
  },
  // A locked control shows its data-auth-reason in the sheet, a field the field default, a button the action default;
  // the header button opens the sheet without a reason line.
  async login_reason_line() {
    const { p, btn } = await lockedPage(true);
    btn.setAttribute('data-auth-reason', 'Dodawanie modułu wymaga logowania.');
    btn.click();
    assert.strictEqual(p.doc.querySelector('.sheet-reason').textContent, 'Dodawanie modułu wymaga logowania.');
    p.doc.querySelector('button[data-action="cancel"]').click();
    await tick();
    btn.removeAttribute('data-auth-reason');
    btn.click();
    assert.strictEqual(p.doc.querySelector('.sheet-reason').textContent, 'Ta zmiana wymaga logowania.');
    p.doc.querySelector('button[data-action="cancel"]').click();
    await tick();
    lockedField(p).dispatchEvent(new Event('keydown', { bubbles: true, init: { key: 'a' } }));
    assert.strictEqual(p.doc.querySelector('.sheet-reason').textContent, 'Zmiana ustawień wymaga logowania.');
    p.doc.querySelector('button[data-action="cancel"]').click();
    await tick();
    p.doc.querySelector('#access-btn').click();
    assert.strictEqual(p.doc.querySelector('.sheet-reason'), null);
  },
  // An empty password is refused in the sheet without calling the login hook.
  async login_empty_password() {
    const { p } = await lockedPage(true);
    run(p, 'openLogin();');
    await submitLogin(p, '');
    assert.strictEqual(p.doc.querySelector('#sheet-password-err').textContent, 'Wpisz hasło.');
    assert.strictEqual(run(p, 'lastPassword'), '');
    assert.ok(p.doc.querySelector('#sheet').open);
  },
  // A login hook returning a text shows that text; a thrown 429 with Retry-After names the time left, without it
  // "kilka minut"; a thrown network error (status 0) says there is no connection.
  async login_error_texts() {
    const cases = [
      ["'Hasło zmienione gdzie indziej.'", 'Hasło zmienione gdzie indziej.'],
      ["(() => { throw new ApiError(429, 'x', undefined, 300); })()",
        'Za dużo nieudanych prób. Spróbuj ponownie za 5 min.'],
      ["(() => { throw new ApiError(429, 'x'); })()", 'Za dużo nieudanych prób. Spróbuj ponownie za kilka minut.'],
      ["(() => { throw new ApiError(0, 'x'); })()",
        'Brak połączenia z urządzeniem. Sprawdź sieć i spróbuj ponownie.'],
      ["(() => { throw new ApiError(401, 'x', 'password'); })()",
        'Nieprawidłowe hasło. Sprawdź je i spróbuj ponownie.'],
      ["(() => { throw new ApiError(503, 'sprawdzenie hasła jest niedostępne'); })()",
        'sprawdzenie hasła jest niedostępne'],
    ];
    for (const [result, text] of cases) {
      const { p } = await lockedPage(result);
      run(p, 'openLogin();');
      await submitLogin(p, 'pw');
      assert.strictEqual(p.doc.querySelector('#sheet-password-err').textContent, text);
      assert.ok(p.doc.querySelector('#sheet').open);
    }
  },
  // A 429 answer carries its Retry-After seconds in the ApiError; a missing or bad header gives 0.
  async retry_after_in_api_error() {
    for (const [header, sec] of [['120', 120], [null, 0], ['soon', 0], ['-5', 0]]) {
      const { p } = await lockedPage(true);
      p.ctx.AbortController = AbortController;
      p.ctx.fetch = async () => ({ ok: false, status: 429, text: async () => '{"error":"za dużo prób"}',
        headers: { get: n => (n === 'Retry-After' ? header : null) } });
      await assert.rejects(run(p, "api('/api/login', { method: 'POST', body: {}, password: 'x' })"),
        e => e.status === 429 && e.retryAfter === sec);
    }
  },
  // Task stacks without data: the card shows its heading and one empty-state line, no empty table.
  memory_stacks_empty_line() {
    const p = page(kIds, ['memory']);
    const card = p.doc.createElement('div');
    card.id = 'mem-stacks';
    p.doc.body.append(card);
    run(p, 'renderStacks([]);');
    assert.strictEqual(card.textContent, 'Stosy zadańUrządzenie nie podało stosów zadań.');
    assert.strictEqual(card.querySelector('table'), null);
    run(p, "renderStacks([{ name: 'net', running: true, psram: false, bytes: 4096, min_free: 1024 }]);");
    assert.ok(card.querySelector('table'));
  },
  // A heap card lists the 12 largest blocks by name; the smaller ones share one row with their count and sum.
  memory_heap_top_blocks() {
    const p = page(kIds, ['memory']);
    const card = p.doc.createElement('div');
    card.id = 'mem-psram';
    p.doc.body.append(card);
    const blocks = Array.from({ length: 15 }, (_, i) => `{ name: 'b${i}', owner: '', bytes: ${(i + 1) * 100}, count: 1 }`);
    run(p, `renderHeap('mem-psram', 'PSRAM', { total: 100000, used: 20000, free: 80000, listed: 12000,
      unattributed: 8000, largest: 1, min_free: 1, blocks: [${blocks.join(',')}] });`);
    const rows = card.querySelectorAll('tbody tr');
    assert.strictEqual(rows.length, 14);
    assert.strictEqual(rows[0].querySelector('.mem-name').textContent, 'b14');
    assert.strictEqual(rows[12].querySelector('.mem-name').textContent, 'Pozostałe zgłoszone (mniejsze)');
    assert.strictEqual(rows[12].querySelector('.mem-meta').textContent, '3 bloki');
    assert.strictEqual(rows[12].querySelector('td').textContent, '600 B');
  },
  // The flash card is one fold, closed at first; a redraw keeps it open once the user opened it.
  memory_flash_folded() {
    const p = page(kIds, ['memory']);
    const card = p.doc.createElement('div');
    card.id = 'mem-flash';
    p.doc.body.append(card);
    run(p, "renderFlash({ chip_bytes: 16777216, partitions: [] }, {});");
    const fold = card.firstElementChild;
    assert.strictEqual(fold.tagName.toLowerCase(), 'details');
    assert.strictEqual(fold.open, false);
    assert.ok(fold.querySelector('summary h2'));
    fold.open = true;
    run(p, "renderFlash({ chip_bytes: 16777216, partitions: [] }, {});");
    assert.strictEqual(card.firstElementChild.open, true);
  },
  // The partition table sits in a focusable scroll box named like the table.
  memory_partitions_scroll_box() {
    const p = page(kIds, ['memory']);
    const card = p.doc.createElement('div');
    card.id = 'mem-flash';
    p.doc.body.append(card);
    run(p, "renderFlash({ chip_bytes: 16777216, partitions: [] }, {});");
    const box = card.querySelector('.mem-scroll');
    assert.ok(box && box.querySelector('table.parts'));
    assert.strictEqual(box.getAttribute('tabindex'), '0');
    assert.strictEqual(box.getAttribute('aria-label'), 'Tablica partycji');
  },
  // The assets line leaves out the checksum part when the checksum is empty (D24) and keeps it otherwise.
  assets_line_without_checksum() {
    const p = page(kIds, ['ota']);
    const line = p.doc.createElement('p');
    line.id = 'assets-now';
    p.doc.body.append(line);
    const cases = [
      ["{ state: 'ok', version: 3, checksum: '' }", 'Na urządzeniu: wersja formatu 3.'],
      ["{ state: 'ok', version: 3, checksum: 'ab12' }", 'Na urządzeniu: wersja formatu 3, suma kontrolna ab12.'],
      ["{ state: 'incomplete', version: 3, checksum: '' }",
        'Na urządzeniu: wersja formatu 3 (czcionki z innej kompilacji).'],
      ["{ state: 'incomplete', version: 3, checksum: 'ab12' }",
        'Na urządzeniu: wersja formatu 3, suma kontrolna ab12 (czcionki z innej kompilacji).'],
    ];
    for (const [a, text] of cases) {
      run(p, `renderAssetsOta(${a});`);
      assert.strictEqual(line.textContent, text);
    }
  },
  // labelWide (string or getter) names the side-nav entry and, from 960 px, the header title; below 960 px the tab bar
  // and the title take label; the title follows a crossing of 960 px.
  async label_wide_per_view() {
    const p = page();
    await run(p, "defineSections([{ id: 'overview', label: 'Przegląd', icon: 'overview', place: 'tab' }, " +
      "{ id: 'system', label: 'Pamięć', labelWide: 'Zasoby', icon: 'memory', place: 'more' }, " +
      "{ id: 'log', label: 'Dziennik', labelWide: () => 'Logi', icon: 'wrench', place: 'more' }]); route();");
    await tick();
    assert.strictEqual(p.doc.querySelector('#shell-nav a[data-id="system"]').textContent, 'Zasoby');
    assert.strictEqual(p.doc.querySelector('#shell-nav a[data-id="log"]').textContent, 'Logi');
    assert.strictEqual(p.doc.querySelector('#shell-nav a[data-id="overview"]').textContent, 'Przegląd');
    await go(p, '#system');
    assert.strictEqual(p.doc.querySelector('#shell-title').textContent, 'Pamięć');
    p.media.wide = true;
    p.media.fns.forEach(fn => fn());
    assert.strictEqual(p.doc.querySelector('#shell-title').textContent, 'Zasoby');
    p.media.wide = false;
    p.media.fns.forEach(fn => fn());
    assert.strictEqual(p.doc.querySelector('#shell-title').textContent, 'Pamięć');
    run(p, "setBadge('system', 2);");
    assert.strictEqual(p.doc.querySelector('#shell-nav a[data-id="system"]').getAttribute('aria-label'), 'Zasoby (2)');
  },
  // The icon set (0.38.0) has exactly the 18 keys of contract 12.3, each one path string of the outline set.
  icon_set_keys() {
    const p = page();
    assert.deepStrictEqual(run(p, 'Object.keys(SHELL_ICONS)'), kIconKeys);
    for (const k of kIconKeys) {
      const d = run(p, `SHELL_ICONS[${JSON.stringify(k)}]`);
      assert.strictEqual(typeof d, 'string', k);
      assert.match(d, /^M[\d.]+ [\d.]+[MmLlHhVvCcSsQqTtAaZz\d.\s,-]*$/, k);
    }
  },
  // Every key draws as an aria-hidden <svg class="icon"> on the 24 x 24 view box with one path of that key.
  icon_draws_outline_path() {
    const p = page();
    for (const k of kIconKeys) {
      const svg = run(p, `icon(${JSON.stringify(k)})`);
      assert.deepStrictEqual([svg.getAttribute('viewBox'), svg.getAttribute('aria-hidden'), svg.getAttribute('class'),
        svg.children.length, svg.children[0].getAttribute('d')],
      ['0 0 24 24', 'true', 'icon', 1, run(p, `SHELL_ICONS[${JSON.stringify(k)}]`)], k);
    }
  },
  // An unknown icon name draws the "more" icon.
  icon_unknown_draws_more() {
    const p = page();
    assert.strictEqual(run(p, "icon('no-such-icon')").children[0].getAttribute('d'), run(p, 'SHELL_ICONS.more'));
  },
  // The keys of the icon set are the ones contract 12.3 lists.
  icon_keys_in_contract() {
    const text = fs.readFileSync(path.join(kRoot, 'docs', 'contract.md'), 'utf8').replace(/\s+/g, ' ');
    assert.ok(text.includes(`same 18 keys as before (\`${kIconKeys.join(' ')}\`)`));
  },
  // The search field reports its text and the clear button empties it.
  search_field_clear() {
    const p = page();
    run(p, "var got = []; document.body.append(searchField('q', t => got.push(t)));");
    const input = p.doc.querySelector('#q');
    input.value = 'lamp';
    input.dispatchEvent(new Event('input'));
    p.doc.querySelector('.search-clear').click();
    assert.deepStrictEqual(JSON.parse(run(p, 'JSON.stringify(got)')), ['lamp', '']);
    assert.strictEqual(p.doc.querySelector('.search label').textContent, 'Szukaj');
  },
  // The shell's texts have their Polish defaults and a product replaces them per key.
  page_text_keys() {
    const p = page();
    const want = { shellMore: 'Więcej', shellLogin: 'Zaloguj się', shellLogout: 'Wyloguj', shellPassword: 'Hasło',
      shellCancel: 'Anuluj', shellSave: 'Zapisz', shellClose: 'Zamknij', shellSearch: 'Szukaj',
      shellUnsaved: 'Niezapisane zmiany', shellSaved: 'Zapisano',
      shellSaveRestart: 'Zapisz i uruchom ponownie' };
    for (const [k, v] of Object.entries(want)) assert.strictEqual(run(p, `pageText('${k}')`), v);
    run(p, "setPageTexts({ shellMore: 'More' })");
    assert.strictEqual(run(p, "pageText('shellMore')"), 'More');
  },
  // Without the advancedMode hook nothing is hidden: no switch, <html> carries `advanced`, an advanced entry shows.
  async advanced_without_hook_shows_all() {
    const p = page();
    await startAdvanced(p, '{}');
    assert.strictEqual(p.doc.querySelector('.nav-advanced'), null);
    assert.strictEqual(p.doc.documentElement.classList.contains('advanced'), true);
    assert.strictEqual(run(p, 'shell.advanced'), true);
    assert.deepStrictEqual(sideIds(p), ['overview', 'list', 'settings', 'network', 'system', 'log']);
  },
  // Without the hook setAdvanced() changes nothing and stores nothing.
  async advanced_without_hook_cannot_switch() {
    const p = page();
    await startAdvanced(p, '{}');
    assert.strictEqual(await run(p, 'setAdvanced(false)'), true);
    assert.strictEqual(run(p, 'shell.advanced'), true);
    assert.strictEqual(p.store.has('advanced'), false);
  },
  // With the hook the view starts simple: no class on <html>, the switch off, the advanced entry out of both
  // navigations.
  async advanced_starts_off_with_hook() {
    const p = page();
    await startAdvanced(p);
    assert.strictEqual(p.doc.documentElement.classList.contains('advanced'), false);
    assert.strictEqual(run(p, 'shell.advanced'), false);
    assert.strictEqual(p.doc.querySelector('#shell-advanced').checked, false);
    assert.deepStrictEqual(sideIds(p), ['overview', 'list', 'settings', 'network', 'system']);
    p.doc.querySelector('#shell-bar .bar-more').click();
    assert.deepStrictEqual(p.doc.querySelectorAll('.sheet-link').map(a => a.getAttribute('data-id')), ['system']);
  },
  // The address of an advanced section shows the first entry while the view is simple.
  async advanced_section_not_routed_when_off() {
    const p = page();
    await startAdvanced(p);
    await go(p, '#log');
    assert.deepStrictEqual(shownSections(p), ['overview']);
  },
  // The hook's defaultOn starts the view advanced when nothing is stored.
  async advanced_default_on() {
    const p = page();
    await startAdvanced(p, '{ advancedMode: () => ({ defaultOn: true }) }');
    assert.strictEqual(run(p, 'shell.advanced'), true);
    assert.strictEqual(p.doc.querySelector('#shell-advanced').checked, true);
    assert.strictEqual(p.doc.documentElement.classList.contains('advanced'), true);
  },
  // The stored choice wins over the default, both ways.
  async advanced_stored_choice_wins() {
    const on = page();
    on.store.set('advanced', '1');
    await startAdvanced(on);
    assert.strictEqual(run(on, 'shell.advanced'), true);
    const off = page();
    off.store.set('advanced', '0');
    await startAdvanced(off, '{ advancedMode: () => ({ defaultOn: true }) }');
    assert.strictEqual(run(off, 'shell.advanced'), false);
  },
  // The switch of the side navigation turns the view on: class, stored "1", the entry back, the switch on.
  async advanced_switch_turns_on() {
    const p = page();
    await startAdvanced(p);
    p.doc.querySelector('#shell-advanced').click();
    await tick();
    assert.strictEqual(p.doc.documentElement.classList.contains('advanced'), true);
    assert.strictEqual(p.store.get('advanced'), '1');
    assert.deepStrictEqual(sideIds(p), ['overview', 'list', 'settings', 'network', 'system', 'log']);
    assert.strictEqual(p.doc.querySelector('#shell-advanced').checked, true);
  },
  // Turning the view off while an advanced section is on show leaves it for the first entry and stores "0".
  async advanced_switch_off_leaves_section() {
    const p = page();
    p.store.set('advanced', '1');
    await startAdvanced(p);
    await go(p, '#log');
    assert.deepStrictEqual(shownSections(p), ['log']);
    p.doc.querySelector('#shell-advanced').click();
    await tick();
    assert.strictEqual(p.store.get('advanced'), '0');
    assert.deepStrictEqual(shownSections(p), ['overview']);
    assert.strictEqual(p.doc.documentElement.classList.contains('advanced'), false);
  },
  // setAdvanced() with the state it already has stores nothing.
  async advanced_same_state_is_no_change() {
    const p = page();
    await startAdvanced(p);
    await run(p, 'setAdvanced(false)');
    assert.strictEqual(p.store.has('advanced'), false);
  },
  // The redrawn side navigation gives the focus back to its new switch.
  async advanced_switch_keeps_focus() {
    const p = page();
    await startAdvanced(p);
    const box = p.doc.querySelector('#shell-advanced');
    box.focus();
    box.click();
    await tick();
    const now = p.doc.querySelector('#shell-advanced');
    assert.notStrictEqual(now, box);
    assert.strictEqual(p.doc.activeElement, now);
  },
  // The switch carries the label text, the hook's help key, the product's "?" element and the lock exemption.
  async advanced_switch_parts() {
    const p = page();
    await startAdvanced(p, "{ advancedMode: () => ({ help: 'nav.advanced', " +
      "helpButton: h('button', { class: 'help-btn', text: '?' }) }) }");
    const row = p.doc.querySelector('#shell-nav .nav-advanced');
    const box = row.querySelector('input');
    assert.strictEqual(row.querySelector('label').textContent, 'Tryb zaawansowany');
    assert.strictEqual(row.querySelector('label').getAttribute('for'), 'shell-advanced');
    assert.strictEqual(box.getAttribute('role'), 'switch');
    assert.strictEqual(box.getAttribute('data-help'), 'nav.advanced');
    assert.strictEqual(box.getAttribute('data-no-lock'), '');
    assert.strictEqual(row.querySelector('.help-btn').textContent, '?');
  },
  // Without a help key the switch has no data-help and the row no "?".
  async advanced_switch_without_help() {
    const p = page();
    await startAdvanced(p);
    const row = p.doc.querySelector('#shell-nav .nav-advanced');
    assert.strictEqual(row.querySelector('input').getAttribute('data-help'), null);
    assert.strictEqual(row.querySelector('button'), null);
  },
  // The "Więcej" sheet holds its own switch; a change redraws the rows and keeps the sheet open.
  async advanced_sheet_switch_redraws_rows() {
    const p = page();
    await startAdvanced(p);
    p.doc.querySelector('#shell-bar .bar-more').click();
    const sheet = p.doc.querySelector('#sheet');
    const box = sheet.querySelector('#shell-advanced-sheet');
    box.click();
    await tick();
    assert.ok(sheet.open);
    assert.strictEqual(sheet.querySelector('#shell-advanced-sheet'), box);
    assert.deepStrictEqual(sheet.querySelectorAll('.sheet-link').map(a => a.getAttribute('data-id')),
      ['system', 'log']);
    assert.strictEqual(p.doc.querySelector('#shell-advanced').checked, true);
  },
  // With the hook the tab bar has "Więcej" also without more entries: its sheet is the phone's place of the switch.
  async advanced_more_button_without_more_entries() {
    const p = page();
    await run(p, "defineSections([{ id: 'overview', label: 'P', icon: 'overview', place: 'tab' }], " +
      '{ advancedMode: () => ({}) })');
    assert.strictEqual(p.doc.querySelector('#shell-bar .bar-more').textContent, 'Więcej');
    assert.strictEqual(p.doc.querySelector('.nav-legend'), null);
    assert.ok(p.doc.querySelector('#shell-advanced'));
  },
  // A blocked storage neither stops the start nor the switch: the default applies and the choice lasts the page.
  async advanced_storage_blocked() {
    const p = page();
    run(p, "localStorage.getItem = () => { throw new Error('blocked'); }; " +
      "localStorage.setItem = () => { throw new Error('blocked'); };");
    await startAdvanced(p);
    assert.strictEqual(run(p, 'shell.advanced'), false);
    await run(p, 'setAdvanced(true)');
    assert.strictEqual(run(p, 'shell.advanced'), true);
    assert.deepStrictEqual(p.errors, []);
  },
  // The label of the switch is a page text with a Polish default.
  advanced_label_text() {
    const p = page();
    assert.strictEqual(run(p, "pageText('shellAdvanced')"), 'Tryb zaawansowany');
    run(p, "setPageTexts({ shellAdvanced: 'Advanced mode' })");
    assert.strictEqual(run(p, "pageText('shellAdvanced')"), 'Advanced mode');
  },
  // Without navGroups the side navigation and the tab bar keep the pre-0.35.0 DOM.
  async groups_absent_old_dom() {
    const p = page();
    await start(p);
    assert.deepStrictEqual(navShape(p.doc.querySelector('#shell-nav')), ['a.nav-link:overview', 'a.nav-link:list',
      'a.nav-link:settings', 'a.nav-link:network', 'p.nav-legend:Ustawienia i diagnostyka', 'a.nav-link:system',
      'a.nav-link:log']);
    assert.deepStrictEqual(navShape(p.doc.querySelector('#shell-bar')), ['a.nav-link:overview', 'a.nav-link:list',
      'a.nav-link:settings', 'a.nav-link:network', 'button.nav-link bar-more:Więcej']);
  },
  // With navGroups the side navigation lists the ungrouped entries, then one group per non-empty group, no legend.
  async groups_side_order() {
    const p = page();
    await startGroups(p);
    assert.deepStrictEqual(navShape(p.doc.querySelector('#shell-nav')), ['a.nav-link:overview', 'a.nav-link:list',
      'details.nav-group:cfg', 'details.nav-group:diag']);
    assert.deepStrictEqual(navShape(sideGroup(p, 'cfg')), ['summary.nav-legend:Konfiguracja', 'a.nav-link:settings',
      'a.nav-link:network']);
    assert.strictEqual(sideGroup(p, 'empty'), null);
    assert.deepStrictEqual(p.errors, []);
  },
  // A group whose entries are all advanced is not shown in the simple view.
  async groups_advanced_hidden() {
    const p = page();
    const table = kGroupTable.replace("id: 'system',", "id: 'system', advanced: true,")
      .replace("id: 'log',", "id: 'log', advanced: true,");
    await startGroups(p, table, kGroupHooks.replace('navGroups', 'advancedMode: () => ({}), navGroups'));
    assert.strictEqual(sideGroup(p, 'diag'), null);
    assert.ok(sideGroup(p, 'cfg'));
  },
  // Groups start from their open default.
  async groups_open_defaults() {
    const p = page();
    await startGroups(p);
    assert.strictEqual(sideGroup(p, 'cfg').getAttribute('open'), '');
    assert.strictEqual(sideGroup(p, 'diag').getAttribute('open'), null);
  },
  // A toggle survives refreshSections() and is never written to localStorage.
  async groups_toggle_kept_not_stored() {
    const p = page();
    await startGroups(p);
    const before = p.store.size;
    toggleGroup(sideGroup(p, 'diag'));
    toggleGroup(sideGroup(p, 'cfg'));
    await run(p, 'refreshSections()');
    assert.strictEqual(sideGroup(p, 'diag').getAttribute('open'), '');
    assert.strictEqual(sideGroup(p, 'cfg').getAttribute('open'), null);
    assert.strictEqual(p.store.size, before);
  },
  // The group of the section shown on page load opens; the others keep their defaults (Q1).
  async groups_open_on_load() {
    const p = page();
    p.location.hash = '#log';
    await startGroups(p);
    assert.strictEqual(sideGroup(p, 'diag').getAttribute('open'), '');
    assert.strictEqual(sideGroup(p, 'cfg').getAttribute('open'), '');
    await go(p, '#overview');
    toggleGroup(sideGroup(p, 'diag'));
    await go(p, '#system');
    assert.strictEqual(sideGroup(p, 'diag').getAttribute('open'), null);
  },
  // Getter place and group are re-read by refreshSections().
  async groups_getters_reread() {
    const p = page();
    run(p, "var where = 'tab'; var grp = '';");
    const table = kGroupTable.replace("place: 'tab' },\n  { id: 'list'", "place: () => where, group: () => grp },\n" +
      "  { id: 'list'");
    await startGroups(p, table);
    assert.strictEqual(p.doc.querySelector('#shell-bar .nav-link').getAttribute('data-id'), 'overview');
    run(p, "where = 'more'; grp = 'diag';");
    await run(p, 'refreshSections()');
    assert.notStrictEqual(p.doc.querySelector('#shell-bar .nav-link').getAttribute('data-id'), 'overview');
    assert.deepStrictEqual(navShape(sideGroup(p, 'diag')), ['summary.nav-legend:Diagnostyka',
      'a.nav-link:overview', 'a.nav-link:system', 'a.nav-link:log']);
    assert.deepStrictEqual(p.errors, []);
  },
  // A getter place with a bad value is logged and shown as a more entry; a bad static group throws.
  async groups_bad_values() {
    const p = page();
    await startGroups(p, kGroupTable.replace("id: 'list', label: 'Lista', icon: 'list', place: 'tab'",
      "id: 'list', label: 'Lista', icon: 'list', place: () => 'side'"));
    assert.ok(p.errors.some(e => /place "side" read/.test(e)), p.errors.join());
    assert.ok(!p.doc.querySelector('#shell-bar .nav-link[data-id="list"]'));
    const q = page();
    assert.throws(() => run(q, "defineSections([{ id: 'a', label: 'a', icon: 'list', place: 'tab', group: 3 }])"),
      /group must be a string or a getter/);
  },
  // The "Więcej" sheet groups the more entries like the side navigation and repeats no tab entry.
  async groups_more_sheet() {
    const p = page();
    await startGroups(p);
    p.doc.querySelector('#shell-bar .bar-more').click();
    const nav = p.doc.querySelector('#sheet .sheet-nav');
    assert.deepStrictEqual(navShape(nav), ['details.nav-group:diag']);
    assert.deepStrictEqual(navShape(nav.children[0]), ['summary.nav-legend:Diagnostyka',
      'a.nav-link sheet-link:system', 'a.nav-link sheet-link:log']);
    toggleGroup(nav.children[0]);
    assert.strictEqual(sideGroup(p, 'diag').getAttribute('open'), '');
  },
  // The flag badge shows "!" with shellBadgeFlag in aria-label, lights the "Więcej" dot and goes on false.
  async badge_flag() {
    const p = page();
    await start(p);
    run(p, "setBadge('system', true)");
    const a = p.doc.querySelector('#shell-nav .nav-link[data-id="system"]');
    assert.strictEqual(a.querySelector('.badge').textContent, '!');
    assert.strictEqual(a.getAttribute('aria-label'), 'System (wymaga uwagi)');
    assert.ok(p.doc.querySelector('#shell-bar .bar-more').classList.contains('has-badge'));
    run(p, "setBadge('system', false)");
    assert.strictEqual(a.querySelector('.badge'), null);
    assert.ok(!p.doc.querySelector('#shell-bar .bar-more').classList.contains('has-badge'));
  },
  // A badge inside a closed group puts the dot on its summary; opening the group removes the dot.
  async groups_closed_badge_dot() {
    const p = page();
    await startGroups(p);
    run(p, "setBadge('log', 2)");
    const summary = sideGroup(p, 'diag').querySelector('summary');
    assert.ok(summary.classList.contains('has-badge'));
    toggleGroup(sideGroup(p, 'diag'));
    assert.ok(!sideGroup(p, 'diag').querySelector('summary').classList.contains('has-badge'));
  },
  // Every public function the contract (section 12.3) names exists in shell.js.
  contract_functions_exist() {
    const have = new Set(shellFunctions());
    const { pub } = contractFunctions();
    assert.ok(pub.length >= 9, `public block parsed: ${pub}`);
    assert.deepStrictEqual(pub.filter(n => !have.has(n)), []);
  },
  // Every function shell.js gives the page is named in the contract, as public or internal.
  shell_functions_in_contract() {
    const { pub, internal } = contractFunctions();
    const named = new Set([...pub, ...internal]);
    assert.deepStrictEqual(shellFunctions().filter(n => !named.has(n)), []);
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
