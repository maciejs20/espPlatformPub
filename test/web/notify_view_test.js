// Tests of the pure notifier page view (web/js/notify_view.js, docs/contract.md §31 page): both product shapes, exact
// HTML of key fragments, escaping, the window list limits, every settings and check body rule, queue reasons, the
// test follow.  Runs util.js and notify_view.js in a context without a DOM.
// Run from the tree root: test/scripts/notify_view/run.sh (node test/web/notify_view_test.js, TZ=UTC)
'use strict';

const assert = require('assert');
const fs = require('fs');
const path = require('path');
const vm = require('vm');
const fx = require('./support/notify_fixtures.js');

const kRoot = path.join(__dirname, '..', '..');

// A context with util.js and notify_view.js loaded; returns notifyView.
function load() {
  const ctx = vm.createContext({
    console, setTimeout, clearTimeout, AbortController, Object, Promise,
    localStorage: { getItem: () => null, setItem() {}, removeItem() {} },
    document: { documentElement: {}, querySelector: () => null, querySelectorAll: () => [], addEventListener() {} },
    window: { addEventListener() {} }, location: {}, navigator: {},
    matchMedia: () => ({ matches: false, addEventListener() {} }),
  });
  for (const name of ['util', 'notify_texts', 'notify_view']) {
    vm.runInContext(fs.readFileSync(path.join(kRoot, 'web', 'js', `${name}.js`), 'utf8'), ctx);
  }
  return { view: vm.runInContext('notifyView', ctx), ctx };
}

const { view, ctx } = load();

// A form field as the body builders read it.
function input(name, value, extra = {}) {
  return Object.assign({ name, value: String(value ?? ''), type: 'text', checked: false, dataset: {} }, extra);
}

// The general fields of product A with MQTT chosen as a form would hold them.
function fieldsA(more = []) {
  return [input('notifyEnabled', '', { type: 'checkbox', checked: true }), input('notifyName', ' Dom '),
    input('notifyDailyCap', '15', { type: 'number' }), input('notifyChannel', 'mqtt'),
    input('notifyPrefix', 'fixture'), input('notifyAnswer', '', { type: 'checkbox', checked: false }), ...more];
}

// The szybkisms.pl fields: token typed or empty, number with or without an edit, a Clear flag.
function szybkismsFields({ token = '', number = '', edited = false, clear = false } = {}) {
  const numberData = { notifyProtected: 'szybkismsNumber' };
  if (edited) numberData.notifyEdited = '';
  return [input('notifyChannel', 'szybkisms'),
    input('notifySzybkismsToken', token, { type: 'password', dataset: { notifyProtected: 'szybkismsToken' } }),
    input('notifySzybkismsNumber', number, { type: 'tel', dataset: numberData }),
    input('notifySzybkismsTokenClear', '', { type: 'checkbox', checked: clear, dataset: { notifyClear: '' } }),
    input('notifySzybkismsType', '3', { dataset: { notifyKind: 'number' } }), input('notifySzybkismsSender', 'Dom'),
    input('notifySzybkismsSandbox', '', { type: 'checkbox', checked: true })];
}

const tests = {
  // Fault selection order: by text (Polish collation) by default, ties by code; each column both directions.
  code_order_default_and_columns() {
    const rows = [{ code: 'B', text: 'żar', severity: 'warning', enabled: true, notify: 'error' },
      { code: 'A', text: 'łza', severity: 'critical', enabled: false, notify: 'warning' },
      { code: 'D', text: 'zero', severity: 'error', enabled: true, notify: 'critical' },
      { code: 'C', text: 'zero', severity: 'error', enabled: false, notify: 'critical' }];
    const order = (key, desc) => view.codeOrder(rows, key, desc).map(r => r.code).join('');
    assert.strictEqual(view.codeOrder(rows).map(r => r.code).join(''), 'ACDB');
    assert.strictEqual(order('text', true), 'BDCA');
    assert.strictEqual(order('code', false), 'ABCD');
    assert.strictEqual(order('code', true), 'DCBA');
    assert.strictEqual(order('default', false), 'ACDB');
    assert.strictEqual(order('default', true), 'BDCA');
    assert.strictEqual(order('send', false), 'DBAC');
    assert.strictEqual(order('send', true), 'CABD');
    assert.strictEqual(order('notify', false), 'CDBA');
    assert.strictEqual(order('notify', true), 'ABDC');
    assert.strictEqual(order('unknown', false), 'ACDB');
    assert.strictEqual(rows[0].code, 'B');
  },
  // The fault selection card: rows by text, sortable headers with aria-sort on the text column only.
  code_card_sorted_headers() {
    const html = view.pageHtml(fx.statusA(), fx.catalog());
    assert.ok(html.indexOf('data-notify-row="LINK_DOWN"') < html.indexOf('data-notify-row="DISK_FULL"'));
    assert.ok(html.includes('<th scope="col" aria-sort="ascending"><button type="button" class="no-lock notify-sort" ' +
      'data-notify-sort="text">Tekst powiadomienia</button>'));
    assert.strictEqual(html.match(/aria-sort="none"/g).length, 8);
  },
  // Fault selection split by default severity: one card per severity with entries, each its own table; no filter.
  codes_split_by_severity() {
    const cat = [...fx.catalog(), { code: 'B_ERR', text: 'b', source: '', severity: 'error', chosen: 'error',
      enabled: true, selectable: true }, { code: 'A_ERR', text: 'a', source: '', severity: 'error', chosen: 'error',
      enabled: true, selectable: true }];
    const html = view.pageHtml(fx.statusA(), cat);
    const cardOf = code => {
      const at = html.indexOf(`data-notify-row="${code}"`);
      return html.slice(0, at).match(/data-notify-codes="(\w+)"/g).pop();
    };
    assert.strictEqual(cardOf('LINK_DOWN'), 'data-notify-codes="critical"');
    assert.strictEqual(cardOf('A_ERR'), 'data-notify-codes="error"');
    assert.strictEqual(cardOf('DISK_FULL'), 'data-notify-codes="warning"');
    assert.ok(html.indexOf('data-notify-row="A_ERR"') < html.indexOf('data-notify-row="B_ERR"'));
    assert.ok(html.includes('<h2>Usterki krytyczne'));
    assert.ok(html.includes('<h2>Usterki o wadze Błąd'));
    assert.ok(html.includes('<h2>Ostrzeżenia'));
    assert.ok(!html.includes('data-notify-filter'));
    assert.ok(html.includes('<div data-notify-field="notifyCodes"><div class="section-heading"><div><h2>Wybór usterek' +
      '<span class="notify-help" data-notify-help="CodesTitle"></span></h2></div></div>'));
    assert.ok(!html.includes('data-notify-row="HIDDEN"'));
    const onlyCritical = view.pageHtml(fx.statusA(), fx.catalog().slice(0, 1));
    assert.ok(!onlyCritical.includes('data-notify-codes="warning"'));
  },
  // Sub-tabs: tablist with two tabs, the settings part shown by default, the categories part hidden; one form
  // holds both parts; the categories tab drawn current shows its part.
  sub_tabs_markup() {
    const html = view.pageHtml(fx.statusA(), fx.catalog());
    assert.ok(html.includes('<div class="chips notify-tabs" role="tablist" ' +
      'aria-label="Części strony Powiadomienia">'));
    assert.ok(html.includes('<button type="button" class="no-lock" role="tab" id="notify-tab-settings" ' +
      'aria-controls="notify-panel-settings" aria-selected="true" tabindex="0" data-notify-tab="settings">' +
      'Ustawienia</button>'));
    assert.ok(html.includes('aria-selected="false" tabindex="-1" data-notify-tab="categories">Kategorie ' +
      'powiadamiania</button>'));
    assert.ok(html.includes('<div data-notify-panel="categories" id="notify-panel-categories" role="tabpanel" ' +
      'aria-labelledby="notify-tab-categories" hidden>'));
    const form = html.slice(html.indexOf('<form class="notify-form'), html.indexOf('</form>'));
    assert.ok(form.includes('data-notify-panel="settings"') && form.includes('data-notify-codes="critical"'));
    const cats = view.pageHtml(fx.statusA(), fx.catalog(), 'categories');
    assert.ok(cats.includes('aria-labelledby="notify-tab-categories">'));
    assert.ok(cats.includes('<div data-notify-panel="settings" id="notify-panel-settings" role="tabpanel" ' +
      'aria-labelledby="notify-tab-settings" hidden>'));
    assert.strictEqual(view.tabOfHash('kategorie'), 'categories');
    assert.strictEqual(view.tabOfHash(''), 'settings');
    assert.strictEqual(view.tabOfHash('x'), 'settings');
    assert.strictEqual(view.hashOfTab('categories'), 'kategorie');
    assert.strictEqual(view.hashOfTab('settings'), '');
  },
  // Product A: channel select, one window field per severity, no budget, recipient rule, no window list.
  product_a_shape() {
    const html = view.pageHtml(fx.statusA(), fx.catalog());
    assert.ok(html.includes('<select id="notify-channel" name="notifyChannel"><option value="mqtt" selected>MQTT'));
    assert.strictEqual((html.match(/data-notify-severity-field="window"/g) || []).length, 3);
    assert.ok(!html.includes('data-notify-windows'));
    assert.ok(!html.includes('notifySegments'));
    assert.ok(html.includes('<p class="hint">Bez odbiorcy nic nie jest wysyłane.</p>'));
    assert.ok(html.includes('<label for="notify-recipient">Odbiorca (id u odbiorcy MQTT, wszystkie wagi)'));
    assert.ok(html.includes('<input id="notify-recipient" name="notifyRecipient" maxlength="32" value="ops" ' +
      'required>'));
    assert.ok(!html.includes('data-notify-recipient-col'));
    assert.ok(!html.includes('data-notify-severity-field="recipient"'));
    assert.ok(!html.includes('notify-test-recipient'));
    assert.ok(html.includes('<p data-notify-test-target>Test pójdzie do odbiorcy ops.</p>'));
    assert.ok(html.includes('Dziś wysłano 1 z 15 (limit dzienny wszystkich wag).'));
    assert.ok(html.includes('<h2>Dziennik powiadomień (ostatnie 20)'));
    assert.ok(!html.includes('HIDDEN'));
  },
  // Product B: no channel part, window lists, budget field, optional recipient, broker warning, chosen code severity.
  product_b_shape() {
    const html = view.pageHtml(fx.statusB(), fx.catalog());
    assert.ok(!html.includes('notify-channel"'));
    assert.strictEqual((html.match(/data-notify-windows="/g) || []).length, 3);
    assert.ok(html.includes('<input id="notify-segments" name="notifySegments" type="number" min="1" max="5" ' +
      'value="2" required>'));
    assert.ok(!html.includes('Bez odbiorcy nic'));
    assert.ok(html.includes('<input id="notify-recipient" name="notifyRecipient" maxlength="32" value="">'));
    assert.ok(html.includes('<p data-notify-test-target>Test pójdzie do odbiorcy brak.</p>'));
    assert.ok(html.includes('<div class="notify-notice" role="status">Brak połączenia z brokerem MQTT – ' +
      'powiadomienia czekają w kolejce.</div>'));
    assert.ok(html.includes('<b>tak</b>'));
    assert.ok(html.includes('data-notify-code="DISK_FULL" data-notify-code-field="enabled" data-notify-default="true" ' +
      'aria-label'));
    assert.ok(html.includes('<option value="error" selected>Błąd</option>'));
  },
  // The window list: exact markup at 1 of 4 (no Usuń), and at 4 of 4 (no Dodaj okno); one field at max 1.
  window_list_limits() {
    const one = view.windowList('error', ['07:00-22:00'], 4);
    assert.ok(one.includes('data-notify-window-remove="0" hidden>Usuń</button>'));
    assert.ok(one.includes('data-notify-window-add>Dodaj okno</button></div>'));
    const full = view.windowList('error', ['a', 'b', 'c', 'd', 'e'], 4);
    assert.strictEqual((full.match(/data-notify-severity-field="windows"/g) || []).length, 4);
    assert.ok(full.includes('data-notify-window-add hidden>'));
    assert.ok(full.includes('data-notify-window-remove="3">Usuń'));
    assert.ok(view.windowList('error', ['x'], 1).startsWith('<input class="notify-window" ' +
      'data-notify-severity="error" data-notify-severity-field="window" value="x"'));
    assert.deepStrictEqual(Array.from(view.windowsAfter(['a'], -1, 2)), ['a', '']);
    assert.deepStrictEqual(Array.from(view.windowsAfter(['a', 'b'], -1, 2)), ['a', 'b']);
    assert.deepStrictEqual(Array.from(view.windowsAfter(['a', 'b'], 0, 2)), ['b']);
    assert.deepStrictEqual(Array.from(view.windowsAfter(['a'], 0, 2)), ['a']);
  },
  // MQTT message format: a select with both values, the saved one selected, its help placeholder; the body sends it.
  mqtt_format_select() {
    const generic = view.channelFields(fx.statusA(), 'mqtt');
    assert.ok(generic.includes('<div class="field"><label for="notify-mqttFormat">Format wiadomości MQTT<span ' +
      'class="notify-help" data-notify-help="MqttFormat"></span></label><select id="notify-mqttFormat" ' +
      'name="notifyMqttFormat"><option value="generic" selected>Ogólny (&lt;prefix&gt;/notify)</option><option ' +
      'value="zte">zteBridge (/internet/mc889/sms/send)</option></select></div>'));
    const zte = view.channelFields(fx.statusB(), 'mqtt');
    assert.ok(zte.includes('<option value="generic">Ogólny (&lt;prefix&gt;/notify)</option><option value="zte" ' +
      'selected>zteBridge (/internet/mc889/sms/send)</option>'));
    const body = view.formBody(fieldsA([input('notifyMqttFormat', 'zte')]), fx.statusA().page);
    assert.strictEqual(body.notifyMqttFormat, 'zte');
  },
  // zteBridge has a fixed topic (op. 2026-12-01): with it saved the prefix field is hidden and not required and the
  // fixed order topic shows read-only without a name (never sent); with the generic format the reverse.
  mqtt_fixed_topic_with_zte() {
    const zte = view.channelFields(fx.statusB(), 'mqtt');
    assert.ok(zte.includes('<div class="field" hidden><label for="notify-prefix">Prefiks tematów MQTT<span ' +
      'class="notify-help" data-notify-help="Prefix"></span></label><input id="notify-prefix" name="notifyPrefix" ' +
      'maxlength="47" value="fixture"></div>'));
    assert.ok(zte.includes('<div class="field"><label for="notify-fixedTopic">Stały temat wiadomości' +
      '<span class="notify-help" data-notify-help="FixedTopic"></span></label><input id="notify-fixedTopic" ' +
      'value="/internet/mc889/sms/send" readonly></div>'));
    const generic = view.channelFields(fx.statusA(), 'mqtt');
    assert.ok(generic.includes('<div class="field"><label for="notify-prefix">'));
    assert.ok(generic.includes('maxlength="47" value="fixture" required></div>'));
    assert.ok(generic.includes('<div class="field" hidden><label for="notify-fixedTopic">'));
    assert.strictEqual(view.fixedTopic(fx.statusA(), 'zte'), '/internet/mc889/sms/send');
    assert.strictEqual(view.fixedTopic(fx.statusA(), 'generic'), '');
    assert.strictEqual(view.fixedTopic(fx.statusPublic(), 'zte'), '');
  },
  // Public build (no format key, no format list): no format field, no zteBridge text, no format in the body.
  mqtt_format_absent_in_public_build() {
    const fields = view.channelFields(fx.statusPublic(), 'mqtt');
    assert.ok(!fields.includes('notify-mqttFormat'));
    assert.ok(!fields.includes('zteBridge'));
    assert.ok(fields.includes('id="notify-prefix"'));
    assert.ok(!fields.includes('notify-fixedTopic'));
    assert.ok(fields.includes('id="notify-recipient"'));
    const keysOnly = fx.statusA();
    delete keysOnly.page.mqttFormats;
    assert.ok(!view.channelFields(keysOnly, 'mqtt').includes('notify-mqttFormat'));
    const body = view.formBody(fieldsA([]), fx.statusPublic().page);
    assert.ok(!('notifyMqttFormat' in body));
  },
  // Protected values: empty fields with "ustawiony"/"nie ustawiony", never the number; Clear switch only when set.
  protected_values() {
    const status = fx.statusA();
    status.settings.notifySzybkismsNumber = '+48600000001';
    const html = view.channelFields(status, 'szybkisms');
    assert.ok(html.includes('<input id="notify-szybkismsNumber" name="notifySzybkismsNumber" type="tel" ' +
      'maxlength="20" autocomplete="off" value="" data-notify-protected="szybkismsNumber" ' +
      'aria-describedby="notify-szybkismsNumber-hint"><span class="hint" id="notify-szybkismsNumber-hint">' +
      'ustawiony</span>'));
    assert.ok(!html.includes('600000001'));
    assert.ok(html.includes('name="notifySzybkismsTokenClear" data-notify-clear>'));
    assert.ok(html.includes('id="notify-check"'));
    const pushover = view.channelFields(status, 'pushover');
    assert.ok(pushover.includes('<span class="hint" id="notify-pushoverUser-hint">nie ustawiony</span>'));
    assert.ok(!pushover.includes('Clear'));
    assert.ok(view.channelFields(status, 'mqtt').includes('name="notifyPrefix"'));
    assert.strictEqual(view.recipientLine(status, 'szybkisms'), '<p class="notify-recipient-line">SMS-y wszystkich ' +
      'kategorii idą na zapisany numer (ustawiony).</p>');
    assert.strictEqual(view.recipientLine(status, 'mqtt'), '');
  },
  // Path card with channels: gateway down with the backoff end, and without one (null when idle).
  path_gateway() {
    const status = fx.statusA();
    Object.assign(status.path, { channel: 'pushover', gatewayDown: true, backoffUntilMs: Date.UTC(2026, 0, 2, 3, 4) });
    const html = view.pathCard(status);
    assert.ok(html.includes('<b>Pushover</b>'));
    assert.ok(/<b>bramka niedostępna, następna próba [^<]*04<\/b>/.test(html));
    status.path.backoffUntilMs = null;
    assert.ok(view.pathCard(status).includes('<b>bramka niedostępna</b>'));
    assert.ok(!view.pathCard(fx.statusB()).includes('Kanał'));
  },
  // Hostile text in code, text, source and log is escaped.
  escaping() {
    const status = fx.statusA();
    const evil = '<script>"x"&\'</script>';
    const catalog = [{ code: evil, text: evil, source: evil, severity: 'critical', selectable: true }];
    status.log = [{ id: 1, atMs: 0, severity: 'critical', recipient: evil, faults: [{ code: evil, source: evil }],
      text: evil, ref: evil, outcome: 'configError', error: evil, recipients: [] }];
    status.queue = [{ code: evil, source: evil, severity: 'error', reason: 'gather', recovery: false }];
    const html = view.pageHtml(status, catalog);
    assert.ok(!html.includes('<script>'));
    assert.ok(html.includes('&lt;script&gt;&quot;x&quot;&amp;&#39;&lt;/script&gt;'));
  },
  // Queue: the text of every reason, "nieznany" without dueMs; empty queue text.
  queue_reasons() {
    const reasons = ['gather', 'hours', 'repeat', 'cap', 'recipient', 'path', 'held'];
    const html = view.queueCard(reasons.map(reason => ({ code: 'C', severity: 'warning', reason, recovery: false })));
    for (const text of ['zbieranie', 'poza dozwolonymi godzinami', 'odstęp powtórki', 'limit dzienny',
      'brak odbiorcy', 'brak ścieżki powiadomień', 'stan nieznany (diagnostyka wstrzymana)']) {
      assert.ok(html.includes(`<td>${text}</td><td>nieznany</td>`), text);
    }
    assert.ok(view.queueCard([{ code: 'C', severity: 'error', reason: 'cap', dueMs: 0, recovery: true }])
      .includes('<td>Naprawa (Błąd)</td>'));
    assert.ok(view.queueCard([]).includes('Żadna usterka nie czeka na powiadomienie.'));
  },
  // Log: every entry up to page.logEntries, recipient hints, gateway words for an HTTPS channel.
  log_entries_and_hints() {
    const status = fx.statusA();
    status.page.logEntries = 2;
    const entry = id => ({ id, atMs: 0, severity: 'critical', recipient: 'ops', faults: [], text: 't', ref: `r${id}`,
      outcome: 'notSent', error: '', recipients: [{ id: 'ops', status: 'failed', hint: 'h', detail: 'd' }] });
    status.log = [entry(1), entry(2), entry(3)];
    const html = view.logCard(status);
    assert.strictEqual((html.match(/<code>r/g) || []).length, 2);
    assert.ok(html.includes('<td>nie wysłane; ops: failed h d</td>'));
    status.log = [Object.assign(entry(1), { outcome: 'timeout', channel: 'pushover', recipients: [] })];
    assert.ok(view.logCard(status).includes('<td>Pushover</td>'));
    assert.ok(view.logCard(status).includes('<td>brak odpowiedzi bramki</td>'));
    assert.ok(!view.logCard(fx.statusB()).includes('Kanał'));
  },
  // Settings body: only page key names, numbers, trimmed text, severities in seconds, codes of hidden rows too.
  body_general_and_tables() {
    const page = fx.statusA().page;
    const fields = fieldsA([input('notifySegments', '3', { type: 'number' }), input('stray', 'x'),
      input('', '07:00-22:00', { dataset: { notifySeverity: 'error', notifySeverityField: 'window' } }),
      input('', '5', { type: 'number', dataset: { notifySeverity: 'error', notifySeverityField: 'gatherMin' } }),
      input('', '15', { type: 'number', dataset: { notifySeverity: 'error', notifySeverityField: 'repeatMin' } }),
      input('', '', { type: 'checkbox', checked: false, dataset: { notifyCode: 'HID', notifyCodeField: 'enabled' } }),
      input('', 'error', { dataset: { notifyCode: 'HID', notifyCodeField: 'severity' } })]);
    assert.deepStrictEqual(JSON.parse(JSON.stringify(view.formBody(fields, page))), { notifyEnabled: true,
      notifyName: 'Dom', notifyDailyCap: 15, notifyChannel: 'mqtt', notifyPrefix: 'fixture', notifyAnswer: false,
      notifyLevels: { error: { window: '07:00-22:00', gatherS: 300, repeatS: 900 } },
      notifyCodes: { HID: { enabled: false, severity: 'error' } } });
  },
  // Codes: only rows that differ from their catalogue default; all defaults give `codes: {}`; a row set back drops.
  body_codes_only_changed() {
    const page = fx.statusB().page;
    const row = (code, on, sev, defOn = 'true', defSev = 'error') => [
      input('', '', { type: 'checkbox', checked: on,
        dataset: { notifyCode: code, notifyCodeField: 'enabled', notifyDefault: defOn } }),
      input('', sev, { dataset: { notifyCode: code, notifyCodeField: 'severity', notifyDefault: defSev } })];
    const body = fields => JSON.parse(JSON.stringify(view.formBody(fields, page)));
    assert.deepStrictEqual(body([...row('A', true, 'error'), ...row('B', false, 'error', 'false')]),
      { notifyCodes: {} });
    assert.deepStrictEqual(body([...row('A', true, 'warning'), ...row('B', false, 'error', 'false')]),
      { notifyCodes: { A: { enabled: true, severity: 'warning' } } });
    assert.deepStrictEqual(body([...row('A', true, 'error'), ...row('B', true, 'error', 'false')]),
      { notifyCodes: { B: { enabled: true, severity: 'error' } } });
    assert.deepStrictEqual(body([]), {});
  },
  // Code rows carry their catalogue defaults; a default-off code is drawn off.
  code_row_defaults() {
    const status = fx.statusB();
    const html = view.pageHtml(status, [{ code: 'X', text: 't', source: '', severity: 'warning', chosen: 'warning',
      enabled: false, defaultEnabled: false, selectable: true }]);
    assert.ok(html.includes('data-notify-code-field="enabled" data-notify-default="false" aria-label'));
    assert.ok(html.includes('data-notify-code-field="severity" data-notify-default="warning"'));
  },
  // Budget key only with page.budget; window lists as `windows`.
  body_budget_and_windows() {
    const page = fx.statusB().page;
    const fields = [input('notifySegments', '3', { type: 'number' }),
      input('', 'a', { dataset: { notifySeverity: 'critical', notifySeverityField: 'windows' } }),
      input('', 'b', { dataset: { notifySeverity: 'critical', notifySeverityField: 'windows' } })];
    assert.deepStrictEqual(JSON.parse(JSON.stringify(view.formBody(fields, page))),
      { notifySegments: 3, notifyLevels: { critical: { windows: ['a', 'b'] } } });
  },
  // No channel key without channels.
  body_no_channel_keys_without_channels() {
    const body = view.formBody(szybkismsFields({ token: 't', number: '600', edited: true }), fx.statusB().page);
    assert.deepStrictEqual(JSON.parse(JSON.stringify(body)), {});
  },
  // Secret only when typed, number left out unless edited, Clear only when on.
  body_protected_rules() {
    const page = fx.statusA().page;
    const untouched = JSON.parse(JSON.stringify(view.formBody(szybkismsFields(), page)));
    assert.deepStrictEqual(untouched, { notifyChannel: 'szybkisms', notifySzybkismsType: 3,
      notifySzybkismsSender: 'Dom', notifySzybkismsSandbox: true });
    const typed = view.formBody(szybkismsFields({ token: ' tok ', number: '600 000 001', edited: true, clear: true }),
      page);
    assert.strictEqual(typed.notifySzybkismsToken, 'tok');
    assert.strictEqual(typed.notifySzybkismsNumber, '600 000 001');
    assert.strictEqual(typed.notifySzybkismsTokenClear, true);
    const removed = view.formBody(szybkismsFields({ number: '', edited: true }), page);
    assert.strictEqual(removed.notifySzybkismsNumber, '');
  },
  // Check body: the chosen channel and only its credentials.
  check_body() {
    const page = fx.statusA().page;
    const body = view.checkBody(szybkismsFields({ token: 'tok', number: '600', edited: true }), page);
    assert.deepStrictEqual(JSON.parse(JSON.stringify(body)), { channel: 'szybkisms', notifySzybkismsToken: 'tok',
      notifySzybkismsSandbox: true });
    assert.deepStrictEqual(JSON.parse(JSON.stringify(view.checkResult({ ok: true, detail: 'konto x' }))),
      { text: 'Połączenie działa: konto x', ok: true });
    assert.strictEqual(view.checkResult({ ok: false }).text, 'Sprawdzenie nie powiodło się.');
  },
  // Test follow: the answer of the entry once final; null after the limit; a failed read is retried.
  async follow_test() {
    const answers = [Promise.reject(new Error('x')), Promise.resolve({ log: [{ id: 7, outcome: 'pending' }] }),
      Promise.resolve({ log: [{ id: 7, outcome: 'sent' }] })];
    let reads = 0;
    const result = await view.followTest(7, { read: () => answers[reads++], wait: async () => {}, stepMs: 10,
      limitMs: 100 });
    assert.deepStrictEqual(JSON.parse(JSON.stringify(result)),
      { text: 'Wynik testu powiadomienia: wysłane', ok: true });
    const none = await view.followTest(7, { read: async () => ({ log: [] }), wait: async () => {}, stepMs: 10,
      limitMs: 20 });
    assert.strictEqual(none, null);
  },
  // Badge count, repeat rule, row filter, test refusal of an unconfigured HTTPS channel.
  small_rules() {
    assert.strictEqual(view.navCount(fx.statusB()), 1);
    assert.strictEqual(view.navCount(fx.statusA()), null);
    assert.strictEqual(view.repeatProblem('10'), 'notifyRepeatRule');
    assert.strictEqual(view.repeatProblem('0'), '');
    assert.strictEqual(view.repeatProblem('15'), '');
    const status = fx.statusA();
    status.settings.notifyChannel = 'pushover';
    assert.strictEqual(view.testRefusal(status, 'x'), 'Kanał Pushover nie ma tokenu, numeru albo klucza – ' +
      'uzupełnij ustawienia ogólne.');
    assert.strictEqual(view.testRefusal(fx.statusA(), 'x'), 'x');
  },
  // A product's text replaces a notify default; the defaults do not overwrite it at load.
  texts_replaceable() {
    vm.runInContext("setPageTexts({ notifyPage: 'Alerts' })", ctx);
    assert.strictEqual(vm.runInContext("pageText('notifyPage')", ctx), 'Alerts');
  },
};

// Runs every test (async ones awaited) and prints one line each and a total.
async function main() {
  let failed = 0;
  for (const [name, fn] of Object.entries(tests)) {
    try {
      await fn();
      console.log(`OK   ${name}`);
    } catch (e) {
      failed++;
      console.log(`FAIL ${name}: ${e.message}`);
    }
  }
  console.log(`${Object.keys(tests).length} tests, ${failed} failed`);
  process.exit(failed ? 1 : 0);
}

main();
