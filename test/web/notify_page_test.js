// Tests of the notifier page behaviour (web/js/notify_page.js with util.js, shell.js and notify_view.js,
// docs/contract.md §31 page): mount and first draw, a refresh that keeps a dirty form, the "starting" answer, a save refused at a field,
// a successful save, the channel check answer, the channel switch and the window add/remove.  Runs the real scripts on
// the fake DOM of test/web/support/fake_dom.js with a fake api().
// Run from the tree root: test/scripts/notify_page/run.sh (node test/web/notify_page_test.js, TZ=UTC)
'use strict';

const assert = require('assert');
const fs = require('fs');
const path = require('path');
const vm = require('vm');
const { makeDocument, Event } = require('./support/fake_dom');
const fx = require('./support/notify_fixtures.js');

const kRoot = path.join(__dirname, '..', '..');

// A page with one section, the scripts loaded and a fake api answering `routes` (path -> function(opts) or value; a
// thrown value is an ApiError); `inner`: the page is mounted on a div inside a `<section data-section="notify">`, as a
// product mounts it.  Returns the context, the mount element (`section`), the recorded calls and the mounted page.
function page(status, extra = {}, inner = false) {
  const doc = makeDocument();
  let section = doc.createElement('section');
  doc.body.append(section);
  if (inner) {
    section.setAttribute('data-section', 'notify');
    const div = doc.createElement('div');
    section.append(div);
    section = div;
  }
  const timers = [];
  const ctx = vm.createContext({
    document: doc, window: { addEventListener() {} }, location: { hash: '' }, history: {}, Object, Promise, Set, Map,
    Error, setTimeout, clearTimeout, console,
    localStorage: { getItem: () => null, setItem() {}, removeItem() {} },
    matchMedia: () => ({ matches: false, addEventListener() {} }),
    getComputedStyle: () => ({ getPropertyValue: () => '' }),
  });
  for (const name of ['util', 'shell', 'notify_texts', 'notify_view', 'notify_page']) {
    vm.runInContext(fs.readFileSync(path.join(kRoot, 'web', 'js', `${name}.js`), 'utf8'), ctx);
  }
  const calls = [];
  const routes = Object.assign({ '/api/notify': () => status(), '/api/notify/catalog': { catalog: fx.catalog() } },
    extra);
  ctx.fakeApi = async (p, opts = {}) => {
    calls.push({ path: p, opts });
    const answer = routes[p];
    const value = typeof answer === 'function' ? answer(opts) : answer;
    if (value && value.error) throw new ApiError(value.status, value.error, value.field);
    return value;
  };
  // A logged-in viewer: the shell's lock lets the taps through (the lock itself is tested in shell_test.js).
  vm.runInContext('api = fakeApi; toast = () => {}; shell.access = { passwordSet: true, loggedIn: true };', ctx);
  const ApiError = vm.runInContext('ApiError', ctx);
  const env = { setTimeout: (fn, ms) => { timers.push({ fn, ms }); return timers.length; }, clearTimeout() {},
    visible: () => true };
  const view = ctx.notifyPage.mount(section, { status: '/api/notify', env,
    helpButton: key => { const b = doc.createElement('button'); b.setAttribute('data-help-of', key); return b; } });
  return { ctx, doc, section, calls, view, timers };
}

// Lets pending promise callbacks run.
const settle = () => new Promise(resolve => setImmediate(resolve));

// Fires an event of `type` (bubbling) at `el`.
function fire(el, type) {
  el.dispatchEvent(new Event(type, { bubbles: true }));
}

const tests = {
  // A header click sorts only its own table in place and sets aria-sort there, a second click reverses; a typed
  // value stays; the other table keeps the default order by text.
  async sort_header_per_table() {
    const p = page(fx.statusA, { '/api/notify/catalog': { catalog: [...fx.catalog(),
      { code: 'B_WARN', text: 'a warn', source: '', severity: 'warning', chosen: 'warning', enabled: true,
        selectable: true },
      { code: 'A_CRIT', text: 'z crit', source: '', severity: 'critical', chosen: 'critical', enabled: true,
        selectable: true }] } });
    await p.view.show();
    const box = sev => p.section.querySelector(`[data-notify-codes="${sev}"]`);
    const codes = sev => box(sev).querySelectorAll('[data-notify-row]').map(r => r.getAttribute('data-notify-row'));
    assert.deepStrictEqual(codes('critical'), ['LINK_DOWN', 'A_CRIT']);
    assert.deepStrictEqual(codes('warning'), ['B_WARN', 'DISK_FULL']);
    const select = p.section.querySelector('select[data-notify-code="LINK_DOWN"]');
    select.value = 'warning';
    const button = box('critical').querySelector('[data-notify-sort="code"]');
    button.click();
    assert.deepStrictEqual(codes('critical'), ['A_CRIT', 'LINK_DOWN']);
    assert.deepStrictEqual(codes('warning'), ['B_WARN', 'DISK_FULL']);
    assert.strictEqual(button.parentNode.getAttribute('aria-sort'), 'ascending');
    assert.strictEqual(box('warning').querySelector('[data-notify-sort="text"]').parentNode.getAttribute('aria-sort'),
      'ascending');
    button.click();
    assert.deepStrictEqual(codes('critical'), ['LINK_DOWN', 'A_CRIT']);
    assert.strictEqual(button.parentNode.getAttribute('aria-sort'), 'descending');
    assert.strictEqual(p.section.querySelector('select[data-notify-code="LINK_DOWN"]'), select);
    assert.strictEqual(select.value, 'warning');
  },
  // Sub-tabs: a click shows the categories part and writes `#<section>/kategorie`; arrow keys move and focus;
  // show() with `kategorie` in the address opens the categories part.
  async sub_tab_switching() {
    const p = page(fx.statusA);
    const hashes = [];
    p.ctx.history.replaceState = (s, t, url) => hashes.push(url);
    p.section.setAttribute('data-section', 'notify');
    await p.view.show();
    const part = tab => p.section.querySelector(`[data-notify-panel="${tab}"]`);
    const tab = id => p.section.querySelector(`[data-notify-tab="${id}"]`);
    assert.strictEqual(part('settings').hidden, false);
    assert.strictEqual(part('categories').hidden, true);
    tab('categories').click();
    assert.strictEqual(part('categories').hidden, false);
    assert.ok(p.section.querySelectorAll('[data-notify-panel="settings"]').every(el => el.hidden));
    assert.strictEqual(tab('categories').getAttribute('aria-selected'), 'true');
    assert.strictEqual(tab('settings').getAttribute('tabindex'), '-1');
    assert.deepStrictEqual(hashes, ['#notify/kategorie']);
    const key = Object.assign(new Event('keydown', { bubbles: true }), { key: 'ArrowRight' });
    tab('categories').dispatchEvent(key);
    assert.strictEqual(tab('settings').getAttribute('aria-selected'), 'true');
    assert.strictEqual(p.doc.activeElement, tab('settings'));
    assert.deepStrictEqual(hashes, ['#notify/kategorie', '#notify']);
    await p.view.show('kategorie');
    assert.strictEqual(part('categories').hidden, false);
    p.view.hide();
    const q = page(fx.statusA);
    q.ctx.location.hash = '#notify/kategorie';
    await q.view.show();
    assert.strictEqual(q.section.querySelector('[data-notify-panel="categories"]').hidden, false);
  },
  // Mounted on an element inside the section (R-13): the sub-tab still goes into `#<section>/kategorie`, taken from
  // the nearest element with data-section.
  async sub_tab_hash_from_enclosing_section() {
    const p = page(fx.statusA, {}, true);
    const hashes = [];
    p.ctx.history.replaceState = (s, t, url) => hashes.push(url);
    await p.view.show();
    p.section.querySelector('[data-notify-tab="categories"]').click();
    assert.deepStrictEqual(hashes, ['#notify/kategorie']);
  },
  // A save with an invalid field in the hidden part (R-14): the form leaves validation to the page (novalidate), the
  // save sends nothing, shows the part of the field and reports it there.
  async save_shows_invalid_field_of_hidden_part() {
    const p = page(fx.statusA, { '/api/settings/notify': { ok: true, message: 'Zapisano.' } });
    await p.view.show('kategorie');
    const form = p.section.querySelector('#notify-form');
    assert.strictEqual(form.getAttribute('novalidate'), '');
    const field = p.section.querySelector('[data-notify-panel="settings"] [data-notify-severity-field]');
    let reported = 0;
    field.checkValidity = () => false;
    field.reportValidity = () => { reported += 1; return false; };
    fire(p.section.querySelector('select[data-notify-code="LINK_DOWN"]'), 'change');
    fire(form, 'submit');
    await settle();
    assert.strictEqual(p.calls.some(c => c.path === '/api/settings/notify'), false);
    assert.strictEqual(p.section.querySelector('[data-notify-panel="categories"]').hidden, true);
    assert.strictEqual(field.closest('[data-notify-panel]').hidden, false);
    assert.strictEqual(reported, 1);
  },
  // A save from the categories part sends the fields of both parts, the codes only where changed.
  async save_from_categories_sends_both_parts() {
    const p = page(fx.statusA, { '/api/settings/notify': { ok: true, message: 'Zapisano.' } });
    await p.view.show('kategorie');
    const select = p.section.querySelector('select[data-notify-code="LINK_DOWN"]');
    select.value = 'warning';
    fire(select, 'change');
    fire(p.section.querySelector('#notify-form'), 'submit');
    await settle();
    const post = p.calls.find(c => c.path === '/api/settings/notify');
    assert.strictEqual(post.opts.body.notifyName, 'Fixture');
    assert.deepStrictEqual(JSON.parse(JSON.stringify(post.opts.body.notifyCodes)),
      { LINK_DOWN: { enabled: true, severity: 'warning' } });
  },
  // show() reads the status and the catalogue once, draws the page with its save bar and help, arms a refresh.
  async mount_draws_page() {
    const p = page(fx.statusA);
    await p.view.show();
    assert.ok(p.section.querySelector('#notify-form'));
    assert.ok(p.section.querySelector('#notify-form .savebar'));
    assert.ok(p.section.querySelector('[data-help-of="Enabled"]'));
    assert.deepStrictEqual(p.calls.map(c => c.path), ['/api/notify', '/api/notify/catalog']);
    assert.strictEqual(p.timers.length, 1);
    await p.timers[0].fn();
    assert.deepStrictEqual(p.calls.map(c => c.path), ['/api/notify', '/api/notify/catalog', '/api/notify']);
  },
  // A refresh while the form holds edits keeps the form and its value, but redraws the queue.
  async refresh_keeps_dirty_form() {
    let status = fx.statusA();
    const p = page(() => status);
    await p.view.show();
    const name = p.section.querySelector('#notify-name');
    name.value = 'Edytowane';
    fire(name, 'input');
    status = fx.statusA();
    status.queue = [{ code: 'LINK_DOWN', severity: 'critical', reason: 'gather', recovery: false }];
    await p.timers[0].fn();
    assert.strictEqual(p.section.querySelector('#notify-name'), name);
    assert.strictEqual(name.value, 'Edytowane');
    assert.ok(p.section.querySelector('[data-notify-queue]').textContent.includes('zbieranie'));
  },
  // 503 before the first state: the starting line, and a retry after a period draws the page.
  async starting_then_retry() {
    let ready = false;
    const p = page(() => (ready ? fx.statusA() : { error: 'Powiadomienia startują.', status: 503 }));
    await p.view.show();
    assert.strictEqual(p.section.textContent, 'Powiadomienia startują…');
    ready = true;
    await p.timers[0].fn();
    assert.ok(p.section.querySelector('#notify-form'));
  },
  // A save refused with 400 marks its field (aria-invalid and message) and keeps the edits.
  async save_refusal_marks_field() {
    const p = page(fx.statusA, { '/api/settings/notify': { error: 'Nazwa w powiadomieniu: od 1 do 20 znaków.',
      status: 400, field: 'notifyName' } });
    await p.view.show();
    fire(p.section.querySelector('#notify-name'), 'input');
    fire(p.section.querySelector('#notify-form'), 'submit');
    await settle();
    const name = p.section.querySelector('#notify-name');
    assert.strictEqual(name.getAttribute('aria-invalid'), 'true');
    assert.strictEqual(name.closest('.field').querySelector('[data-notify-err]').textContent,
      'Nazwa w powiadomieniu: od 1 do 20 znaków.');
    const post = p.calls.find(c => c.path === '/api/settings/notify');
    assert.strictEqual(post.opts.body.notifyName, 'Fixture');
    assert.strictEqual('notifySzybkismsNumber' in post.opts.body, false);
  },
  // The test form has no recipient input: it posts `{}` and shows the refusal of the route beside the button.
  async test_posts_empty_body() {
    const p = page(fx.statusA, { '/api/notify/test': { error: 'Brak odbiorcy.', status: 400, field: 'recipient' } });
    await p.view.show();
    assert.strictEqual(p.section.querySelector('#notify-test-form input'), null);
    fire(p.section.querySelector('#notify-test-form'), 'submit');
    await settle();
    const post = p.calls.find(c => c.path === '/api/notify/test');
    assert.strictEqual(JSON.stringify(post.opts.body), '{}');
    assert.strictEqual(p.section.querySelector('#notify-test-result').textContent, 'Brak odbiorcy.');
  },
  // A successful save re-reads the status and redraws the form clean.
  async save_success_rereads() {
    const p = page(fx.statusA, { '/api/settings/notify': { ok: true, message: 'Zapisano.' } });
    await p.view.show();
    fire(p.section.querySelector('#notify-name'), 'input');
    fire(p.section.querySelector('#notify-form'), 'submit');
    await settle();
    await settle();
    assert.deepStrictEqual(p.calls.map(c => c.path).slice(2), ['/api/settings/notify', '/api/notify']);
    assert.ok(p.section.querySelector('.savebar-status').textContent.includes('Zapisano.'));
  },
  // Channel switch draws that channel's fields (no MQTT recipient field) and its recipient line; the check answer
  // shows beside it.
  async channel_switch_and_check() {
    const p = page(fx.statusA, { '/api/notify/check': { ok: false, detail: 'HTTP 401' } });
    await p.view.show();
    const select = p.section.querySelector('#notify-channel');
    select.value = 'szybkisms';
    fire(select, 'change');
    assert.ok(p.section.querySelector('#notify-szybkismsToken'));
    assert.strictEqual(p.section.querySelector('#notify-recipient'), null);
    assert.ok(p.section.querySelector('#notify-recipient-line').textContent.includes('SMS-y wszystkich kategorii'));
    p.section.querySelector('#notify-check').click();
    await settle();
    const call = p.calls.find(c => c.path === '/api/notify/check');
    assert.strictEqual(call.opts.body.channel, 'szybkisms');
    assert.strictEqual(p.section.querySelector('#notify-check-result').textContent,
      'Sprawdzenie nie powiodło się: HTTP 401');
  },
  // The format select switches between the prefix field (generic) and the read-only fixed topic (zteBridge); the
  // hidden prefix keeps its value in the saved body.
  async format_switch_fixed_topic() {
    const p = page(fx.statusA);
    await p.view.show();
    const prefix = p.section.querySelector('#notify-prefix');
    const fixed = p.section.querySelector('#notify-fixedTopic');
    const select = p.section.querySelector('#notify-mqttFormat');
    select.value = 'zte';
    fire(select, 'change');
    assert.ok(prefix.closest('.field').hidden);
    assert.ok(!prefix.hasAttribute('required'));
    assert.ok(!fixed.closest('.field').hidden);
    assert.strictEqual(fixed.value, '/internet/mc889/sms/send');
    select.value = 'generic';
    fire(select, 'change');
    assert.ok(!prefix.closest('.field').hidden);
    assert.ok(prefix.hasAttribute('required'));
    assert.ok(fixed.closest('.field').hidden);
  },
  // Window add and remove on a 4-window product keep the list within 1..4 and mark the form edited.
  async window_add_remove() {
    const p = page(fx.statusB);
    await p.view.show();
    const list = () => p.section.querySelector('[data-notify-windows="critical"]');
    for (let i = 0; i < 5; i += 1) list().querySelector('[data-notify-window-add]').click();
    assert.strictEqual(list().querySelectorAll('input').length, 4);
    assert.ok(list().querySelector('[data-notify-window-add]').hidden);
    for (let i = 3; i > 0; i -= 1) list().querySelector(`[data-notify-window-remove="${i}"]`).click();
    assert.strictEqual(list().querySelectorAll('input').length, 1);
    assert.ok(p.section.querySelector('.savebar').classList.contains('dirty'));
  },
  // hide() stops the refresh: a timer firing after it reads nothing.
  async hide_stops_refresh() {
    const p = page(fx.statusB);
    await p.view.show();
    p.view.hide();
    await p.timers[0].fn();
    assert.strictEqual(p.calls.length, 2);
  },
};

// Runs every test and prints one line each and a total.
async function main() {
  let failed = 0;
  for (const [name, fn] of Object.entries(tests)) {
    try {
      await fn();
      console.log(`OK   ${name}`);
    } catch (e) {
      failed++;
      console.log(`FAIL ${name}: ${e.stack}`);
    }
  }
  console.log(`${Object.keys(tests).length} tests, ${failed} failed`);
  process.exit(failed ? 1 : 0);
}

main();
