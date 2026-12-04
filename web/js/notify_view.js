// The shared page "Powiadomienia" of the fault notifier (docs/contract.md §31, sms-alerts.md §GUI), pure part: HTML
// strings from one GET status answer (`page` facts, `settings`, `path`, `warnings`, `today`, `queue`, `log`) and the
// catalogue, and the JSON bodies of the settings and check requests from the form's fields.  No request, no DOM event
// (notify_page.js).  Everything written into HTML goes through esc().  Field help: `data-notify-help` placeholders the
// page fills with the product's helpButton(key).  Texts: PAGE_TEXTS keys `notify*`, defaults NOTIFY_TEXTS of
// notify_texts.js (loaded before this script) added at load (after util.js and shell.js).  Tested under Node
// (test/web/notify_view_test.js).
'use strict';

var notifyView = (() => {
  // The three severities that are sent, in descending order (notify_policy kSeverities).
  const SEVERITIES = ['critical', 'error', 'warning'];
  // The sub-tabs of the page (id, text key); the categories id is also the address hash part `#<section>/kategorie`.
  const TABS = [['settings', 'TabSettings'], ['categories', 'TabCategories']];
  const TAB_HASH = { categories: 'kategorie' };
  const SECONDS_PER_MINUTE = 60;
  // Settings limits of notify_settings.h / notify_api.h: name, prefix, global cap, budget, recipient, gather (60 min),
  // repeat (15 min..7 days), severity cap.
  const LIMITS = { name: 20, prefix: 47, dailyCap: 100, segments: 5, recipient: 32, gatherMin: 60,
    repeatMinMin: 15, repeatMaxMin: 10080, severityCap: 50 };
  // The allowed-hours window as the device reads it, for the browser's check of the cell; the hours are checked there.
  const WINDOW_PATTERN = '\\d{2}:\\d{2}\\s*[\\-–]\\s*\\d{2}:\\d{2}';
  // The channels (https_settings.h kChannelNames): MQTT, the default and the only one with the recipient id setting,
  // and the two HTTPS channels with their own stored recipient each.
  const MQTT = 'mqtt';
  const CHANNELS = [MQTT, 'szybkisms', 'pushover'];
  // szybkisms.pl message types (https_settings.h kSzybkismsTypes) with the text of their label.
  const SZYBKISMS_TYPES = [[1, 'TypePro'], [3, 'TypeEco'], [4, 'TypeTwoWay']];
  // Field lengths of the channel values (https_settings.h): token, Pushover keys, sender, a typed number.
  const TOKEN_MAX = 256;
  const PUSHOVER_KEY = 30;
  const SENDER_MAX = 11;
  const NUMBER_INPUT_MAX = 20;
  // The protected values of the channels (page.channelKeys member names): never shown, "ustawiony"/"nie ustawiony".
  const PROTECTED = ['szybkismsToken', 'szybkismsNumber', 'pushoverToken', 'pushoverUser'];
  // The channel credentials a check takes per channel (source CHECK_KEYS: the number is not part of the check).
  const CHECK_KEYS = { szybkisms: ['szybkismsToken', 'szybkismsSandbox'], pushover: ['pushoverToken', 'pushoverUser'] };

  for (const [key, text] of Object.entries(NOTIFY_TEXTS)) {
    if (typeof PAGE_TEXTS[`notify${key}`] !== 'string') PAGE_TEXTS[`notify${key}`] = text;
  }

  // The page text notify<key> with its places filled; a name with its first letter upper case (text keys from API
  // names); whether there is a text notify<key>.
  const tt = (key, params) => pageText(`notify${key}`, params);
  const cap = name => String(name || '').charAt(0).toUpperCase() + String(name || '').slice(1);
  const hasText = key => typeof PAGE_TEXTS[`notify${key}`] === 'string';

  // HTML-escaped text of any value.
  const esc = value => String(value ?? '').replace(/[&<>"']/g, c => (
    { '&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;', "'": '&#39;' }[c]));

  // The field help placeholder of `key`; the login reason attribute of the change forms.
  const help = key => `<span class="notify-help" data-notify-help="${esc(key)}"></span>`;
  const authAttr = () => ` data-auth-reason="${esc(tt('AuthReason'))}"`;

  // Local date and time of epoch ms in the page locale, or the "none" text.
  const timeText = ms => (typeof ms === 'number'
    ? new Date(ms).toLocaleString(PAGE_TEXTS.locale, { dateStyle: 'short', timeStyle: 'short' }) : tt('None'));

  // A known channel name, else MQTT (a log entry without one).
  const channelOf = value => (CHANNELS.includes(value) ? value : MQTT);
  // Whether `channel` sends to the recipient id setting (MQTT); the channel name as shown.
  const usesRecipientIds = channel => channelOf(channel) === MQTT;
  const channelName = channel => tt(`Channel${cap(channelOf(channel))}`);

  // The chosen channel of a status: the channel key of the settings with channels, else MQTT.
  function chosenChannel(status) {
    const ck = status.page.channelKeys;
    return status.page.channels && ck ? channelOf(status.settings[ck.channel]) : MQTT;
  }

  // The text of an outcome: an HTTPS channel's busy, no connection and no answer speak of its gateway.
  function outcomeText(outcome, channel) {
    const gateway = !usesRecipientIds(channel) && hasText(`Gateway${cap(outcome)}`);
    return tt(`${gateway ? 'Gateway' : 'Outcome'}${cap(outcome)}`);
  }

  // The words of an error code the device sets (noConnection, …); any other error as it came.
  function errorText(error) {
    return /^[a-zA-Z]+$/.test(error || '') && hasText(`Err${cap(error)}`) ? tt(`Err${cap(error)}`) : (error || '');
  }

  // Escaped label of a severity (also never and test).
  const severityLabel = severity => esc(tt(`Sev${cap(severity)}`));
  // Escaped kind of a queue or log entry: its severity, or "Naprawa (<severity>)" for a recovery message.
  const entryKind = entry => (entry.recovery ? esc(tt('RecoveryOf', { severity: tt(`Sev${cap(entry.severity)}`) }))
    : severityLabel(entry.severity));

  // A column header with its help; `num` right-aligns it.
  const th = (key, num = false) => `<th scope="col"${num ? ' class="num"' : ''}>${esc(tt(key))}${help(key)}</th>`;

  // A labelled field; `text` is the label already in words (default: the text of `key`).
  const field = (id, key, input, text = tt(key)) => `<div class="field"><label for="${id}">${esc(text)}${
    help(key)}</label>${input}</div>`;

  // A scrolling table with its caption as label.
  function table(caption, head, rows, cls = '') {
    return `<div class="notify-scroll" role="region" tabindex="0" aria-label="${esc(caption)}"><table ` +
      `class="notify-tbl${cls}"><thead><tr>${head}</tr></thead><tbody>${rows}</tbody></table></div>`;
  }

  // A card: heading notify<key> with help, optional lead line, body, extra attributes (leading space).
  function card(key, body, attrs = '', lead = '') {
    return `<section class="card"${attrs}><div class="section-heading"><div><h2>${esc(tt(key))}${help(key)}</h2>${
      lead ? `<p>${esc(lead)}</p>` : ''}</div></div>${body}</section>`;
  }

  // The warnings as notices; an HTTPS channel has its own words for a configuration fault and missing credentials.
  function warningsHtml(warnings, channel) {
    const https = !usesRecipientIds(channel);
    return (warnings || []).map(w => {
      const gateway = https && (w.code === 'configFault' || w.code === 'recipientMissing') ? 'Gateway' : '';
      const severities = (Array.isArray(w.severities) ? w.severities : []).map(s => tt(`Sev${cap(s)}`)).join(', ');
      const text = tt(`Warn${cap(w.code)}${gateway}`, { severities, channel: channelName(channel),
        error: errorText(w.error) });
      return `<div class="notify-notice" role="status">${esc(text)}</div>`;
    }).join('');
  }

  // The gateway state of an HTTPS channel: reachable, or down with the end of its pause (null when none runs).
  function gatewayText(path) {
    if (!path.gatewayDown) return tt('GatewayOk');
    return typeof path.backoffUntilMs === 'number' ? tt('GatewayPause', { time: timeText(path.backoffUntilMs) })
      : tt('GatewayDown');
  }

  // The path card: channel (with channels), broker or gateway, last answer, configuration fault, receiver silent.
  function pathCard(status) {
    const path = status.path || {};
    const channel = status.page.channels ? channelOf(path.channel) : MQTT;
    const mqtt = usesRecipientIds(channel);
    let broker = tt('MqttOff');
    if (path.mqttEnabled) broker = path.connected ? tt('BrokerConnected') : tt('BrokerDown');
    const last = path.lastAnswer;
    const error = last && errorText(last.error);
    const answer = last ? `${timeText(last.atMs)} – ${outcomeText(last.outcome, channel)}${error ? ` (${error})` : ''}`
      : tt('None');
    const fault = path.configFault ? `${errorText(path.configFault.error)} (${timeText(path.configFault.atMs)})`
      : tt('None');
    const row = (key, value) => `<div class="notify-path-row"><span>${esc(tt(key))}${help(key)}</span><b>${
      esc(value)}</b></div>`;
    return card('PathTitle', `<div class="notify-path">${status.page.channels ? row('ActiveChannel',
      channelName(channel)) : ''}${mqtt ? row('Broker', broker) : row('Gateway', gatewayText(path))}${
      row(mqtt ? 'LastAnswer' : 'LastAnswerGateway', answer)}${row('ConfigFault', fault)}${
      mqtt ? row('BridgeSilent', tt(path.bridgeSilent ? 'Yes' : 'No')) : ''}</div>`, ' data-notify-path');
  }

  // A switch input of settings key `name`.
  const switchInput = (id, name, on) => `<input type="checkbox" role="switch" id="${id}" name="${esc(name)}"${
    on ? ' checked' : ''}>`;

  // A protected channel value (`member` of page.channelKeys): an empty field never filled, the hint "ustawiony" /
  // "nie ustawiony" from `<key><setSuffix>`, and the "Usuń zapisany" switch `<key><clearSuffix>` (only when set).
  function protectedField(status, member, type, max) {
    const ck = status.page.channelKeys;
    const key = ck[member];
    const set = Boolean(status.settings[`${key}${ck.setSuffix}`]);
    const id = `notify-${member}`;
    const hint = `<span class="hint" id="${id}-hint">${esc(tt(set ? 'ValueSet' : 'ValueUnset'))}</span>`;
    const input = `<input id="${id}" name="${esc(key)}" type="${type}" maxlength="${max}" autocomplete="off" ` +
      `value="" data-notify-protected="${member}" aria-describedby="${id}-hint">${hint}`;
    const clear = switchInput(`${id}-clear`, `${key}${ck.clearSuffix}`, false).replace('>', ' data-notify-clear>');
    return field(id, cap(member), input) + (set ? field(`${id}-clear`, 'Clear', clear,
      tt('Clear', { name: tt(cap(member)) })) : '');
  }

  // The check row of an HTTPS channel: the result line and the button.
  const checkRow = () => ('<div class="notify-actions"><span class="msg" id="notify-check-result" role="status" ' +
    `aria-live="polite"></span><button type="button" id="notify-check">${esc(tt('Check'))}</button>${
      help('Check')}</div>`);

  // The fields of szybkisms.pl: token, number (never shown or prefilled), type, sender, sandbox and the check.
  function szybkismsFields(status) {
    const ck = status.page.channelKeys;
    const s = status.settings;
    const types = SZYBKISMS_TYPES.map(([value, key]) => `<option value="${value}"${
      Number(s[ck.szybkismsType]) === value ? ' selected' : ''}>${esc(tt(key))}</option>`).join('');
    return protectedField(status, 'szybkismsToken', 'password', TOKEN_MAX) +
      protectedField(status, 'szybkismsNumber', 'tel', NUMBER_INPUT_MAX) +
      field('notify-szybkismsType', 'SzybkismsType', `<select id="notify-szybkismsType" name="${
        esc(ck.szybkismsType)}" data-notify-kind="number">${types}</select>`) +
      field('notify-szybkismsSender', 'SzybkismsSender', `<input id="notify-szybkismsSender" name="${
        esc(ck.szybkismsSender)}" maxlength="${SENDER_MAX}" value="${esc(s[ck.szybkismsSender])}">`) +
      field('notify-szybkismsSandbox', 'SzybkismsSandbox', switchInput('notify-szybkismsSandbox',
        ck.szybkismsSandbox, s[ck.szybkismsSandbox])) + checkRow();
  }

  // The message format select: only when the page lists the formats (page.mqttFormats [[value, option text], ...],
  // a private build, contract §31); a public build has neither the key nor the list, so no field.
  function formatField(status) {
    const [k, s, formats] = [status.page.keys, status.settings, status.page.mqttFormats];
    if (!k.mqttFormat || !Array.isArray(formats)) return '';
    const options = formats.map(([value, text]) => `<option value="${esc(value)}"${s[k.mqttFormat] === value
      ? ' selected' : ''}>${esc(text)}</option>`).join('');
    return field('notify-mqttFormat', 'MqttFormat',
      `<select id="notify-mqttFormat" name="${esc(k.mqttFormat)}">${options}</select>`);
  }

  // The fixed order topic of the MQTT format `format` (third member of its page.mqttFormats entry: zteBridge,
  // op. 2026-12-01), '' when the format goes under the prefix or the page lists no formats.
  function fixedTopic(status, format) {
    const entry = (status.page.mqttFormats || []).find(item => item[0] === format);
    return entry && typeof entry[2] === 'string' ? entry[2] : '';
  }

  // A field's markup hidden (`on`) by the hidden attribute of its box.
  const hiddenIf = (html, on) => (on ? html.replace('<div class="field">', '<div class="field" hidden>') : html);

  // The MQTT fields: topic prefix (hidden and not required for a format with a fixed topic, whose topic shows
  // read-only and without a name, so it is never sent), message format (formatField), the one recipient (required
  // when the product requires one) and the "receiver answers" switch.
  function mqttFields(status) {
    const [k, s] = [status.page.keys, status.settings];
    const formats = Boolean(k.mqttFormat && Array.isArray(status.page.mqttFormats));
    const topic = formats ? fixedTopic(status, s[k.mqttFormat]) : '';
    const fixed = formats ? hiddenIf(field('notify-fixedTopic', 'FixedTopic', '<input id="notify-fixedTopic" ' +
      `value="${esc(topic)}" readonly>`), !topic) : '';
    return hiddenIf(field('notify-prefix', 'Prefix', `<input id="notify-prefix" name="${esc(k.prefix)}" maxlength="${
      LIMITS.prefix}" value="${esc(s[k.prefix])}"${topic ? '' : ' required'}>`), Boolean(topic)) + fixed +
      formatField(status) +
      field('notify-recipient', 'Recipient', '<input ' +
      `id="notify-recipient" name="${esc(k.recipient)}" maxlength="${LIMITS.recipient}" value="${esc(s[k.recipient])
      }"${status.page.recipientRequired ? ' required' : ''}>`) +
      field('notify-answer', 'Answer', switchInput('notify-answer', k.awaitAnswer, s[k.awaitAnswer]));
  }

  // The fields of the chosen `channel` (default: the saved one): MQTT prefix and answer; szybkisms.pl its five fields;
  // Pushover token and user key; both HTTPS channels the check.  Drawn anew when the channel select changes.
  function channelFields(status, channel = chosenChannel(status)) {
    if (channel === 'szybkisms') return szybkismsFields(status);
    if (channel === 'pushover') {
      return protectedField(status, 'pushoverToken', 'password', PUSHOVER_KEY) +
        protectedField(status, 'pushoverUser', 'password', PUSHOVER_KEY) + checkRow();
    }
    return mqttFields(status);
  }

  // The general card: switch, name, global cap, the budget (page.budget), and the channel select with only the chosen
  // channel's fields (page.channels), else the MQTT fields.
  function generalCard(status) {
    const k = status.page.keys;
    const s = status.settings;
    const number = (id, name, min, max) => `<input id="${id}" name="${esc(name)}" type="number" min="${min}" ` +
      `max="${max}" value="${esc(s[name])}" required>`;
    let channel = '';
    if (status.page.channels) {
      const chosen = chosenChannel(status);
      const options = CHANNELS.map(item => `<option value="${item}"${item === chosen ? ' selected' : ''}>${
        esc(channelName(item))}</option>`).join('');
      channel = field('notify-channel', 'Channel', `<select id="notify-channel" name="${
        esc(status.page.channelKeys.channel)}">${options}</select>`);
    }
    return card('GeneralTitle', '<div class="notify-grid">' +
      field('notify-enabled', 'Enabled', switchInput('notify-enabled', k.enabled, s[k.enabled])) +
      field('notify-name', 'Name', `<input id="notify-name" name="${esc(k.name)}" maxlength="${LIMITS.name}" value="${
        esc(s[k.name])}" required>`) +
      field('notify-dailyCap', 'DailyCap', number('notify-dailyCap', k.dailyCap, 0, LIMITS.dailyCap)) +
      (status.page.budget ? field('notify-segments', 'Segments', number('notify-segments', k.segments, 1,
        LIMITS.segments)) : '') + channel +
      `</div><div class="notify-grid" id="notify-channel-fields">${channelFields(status)}</div>`,
    ` data-notify-field="${esc(k.enabled)}"`);
  }

  // One allowed-hours input of `severity`; `key` is window (one window) or windows (a list).
  function windowInput(severity, key, value) {
    return `<input class="notify-window" data-notify-severity="${severity}" data-notify-severity-field="${key}" ` +
      `value="${esc(value)}" placeholder="00:00-24:00" required pattern="${WINDOW_PATTERN}" title="${
        esc(tt('WindowRule'))}" aria-label="${esc(tt('Window'))} ${severityLabel(severity)}">`;
  }

  // The allowed hours of `severity`: one field when `max` is 1, else a list of 1..max fields with "Usuń" per field
  // (hidden at 1) and "Dodaj okno" (hidden at max).
  function windowList(severity, values, max) {
    if (max <= 1) return windowInput(severity, 'window', values[0] ?? '');
    const list = (values.length ? values : ['']).slice(0, max);
    const items = list.map((value, index) => `<div class="notify-window-item">${windowInput(severity, 'windows',
      value)}<button type="button" class="quiet" data-notify-window-remove="${index}"${
      list.length <= 1 ? ' hidden' : ''}>${esc(tt('WindowRemove'))}</button></div>`).join('');
    return `<div class="notify-windows" data-notify-windows="${severity}" data-max="${max}">${items}<button ` +
      `type="button" class="quiet" data-notify-window-add${list.length >= max ? ' hidden' : ''}>${
        esc(tt('WindowAdd'))}</button></div>`;
  }

  // The window values after the add (index -1) or remove (index >= 0) of one field, within 1..max.
  function windowsAfter(values, index, max) {
    const list = values.slice();
    if (index < 0 && list.length < max) list.push('');
    else if (index >= 0 && list.length > 1) list.splice(index, 1);
    return list;
  }

  // The windows of a severity config (window or windows).
  const windowsOf = config => (Array.isArray(config.windows) ? config.windows : [config.window ?? '']);

  // One row of the severity table (a card below 960 px through data-label).
  function severityRow(status, severity, config) {
    const name = key => `data-notify-severity-field="${key}" data-notify-severity="${severity}"`;
    const label = severityLabel(severity);
    const number = (key, value, min, max, text, step = 'any') => `<input type="number" ${name(key)} min="${min}" ` +
      `max="${max}" step="${step}" value="${esc(value)}" required aria-label="${esc(tt(text))} ${label}">`;
    const cell = (key, body, extra = '') => `<td data-label="${esc(tt(key))}"${extra}>${body}</td>`;
    return `<tr><th scope="row">${label}</th>` +
      cell('SeverityEnabled', `<input type="checkbox" role="switch" ${name('enabled')}${config.enabled ? ' checked'
        : ''} aria-label="${esc(tt('SeverityEnabled'))} ${label}">`) +
      cell('Window', windowList(severity, windowsOf(config), status.page.windows)) +
      cell('Gather', number('gatherMin', config.gatherS / SECONDS_PER_MINUTE, 0, LIMITS.gatherMin, 'Gather')) +
      cell('Repeat', number('repeatMin', config.repeatS / SECONDS_PER_MINUTE, 0, LIMITS.repeatMaxMin, 'Repeat')) +
      cell('SeverityCap', number('dailyCap', config.dailyCap, 0, LIMITS.severityCap, 'SeverityCap', '1')) +
      cell('Today', esc((status.today || {})[severity] || 0), ' class="num"') + '</tr>';
  }

  // The line above the severity table for an HTTPS channel ('' for MQTT): the channel's one recipient, only whether
  // it is stored (the number is never shown).
  function recipientLine(status, channel = chosenChannel(status)) {
    if (usesRecipientIds(channel)) return '';
    const ck = status.page.channelKeys;
    const member = channel === 'szybkisms' ? 'szybkismsNumber' : 'pushoverUser';
    const set = status.settings[`${ck[member]}${ck.setSuffix}`];
    return `<p class="notify-recipient-line">${esc(tt(`RecipientLine${cap(channel)}`,
      { recipient: tt(set ? 'ValueSet' : 'ValueUnset') }))}</p>`;
  }

  // The severity card: today's total of the global cap in the lead, the HTTPS recipient line, the recipient rule
  // when a recipient is required.
  function severityCard(status) {
    const k = status.page.keys;
    const head = th('Severity') + th('SeverityEnabled') + th('Window') + th('Gather') + th('Repeat') +
      th('SeverityCap') + th('Today', true);
    const rows = SEVERITIES.map(sev => severityRow(status, sev, status.settings[k.severities][sev])).join('');
    const rule = status.page.recipientRequired ? `<p class="hint">${esc(tt('RecipientRequired'))}</p>` : '';
    const lead = tt('TodayTotal', { total: (status.today || {}).total || 0, cap: status.settings[k.dailyCap] });
    return card('SeverityTitle', `<div id="notify-recipient-line">${recipientLine(status)}</div>${rule}${
      table(tt('SeverityTitle'), head, rows, ' notify-sev')}`, ` data-notify-field="${esc(k.severities)}"`, lead);
  }

  // One row of the fault selection: code, text, default severity, switch, severity choice.
  function codeRow(entry, codes) {
    const change = codes[entry.code];
    const severity = change ? change.severity : entry.severity;
    const byDefault = entry.defaultEnabled !== false;
    const enabled = change ? change.enabled : byDefault;
    const code = esc(entry.code);
    const options = SEVERITIES.map(item => `<option value="${item}"${item === severity ? ' selected' : ''}>${
      severityLabel(item)}</option>`).join('');
    return `<tr data-notify-row-severity="${esc(entry.severity)}" data-notify-row="${code}" data-notify-text="${
      esc(entry.text)}"><th scope="row"><code>${code}</code></th><td>${
      esc(entry.text)}${entry.source ? ` <span class="hint">[${esc(entry.source)}]</span>` : ''}</td><td>${
      severityLabel(entry.severity)}</td><td><input type="checkbox" role="switch" data-notify-code="${code}" ` +
      `data-notify-code-field="enabled" data-notify-default="${byDefault}"${enabled ? ' checked' : ''} aria-label="${esc(tt('Send'))} ${code}"></td>` +
      `<td><select data-notify-code="${code}" data-notify-code-field="severity" data-notify-default="${
        esc(entry.severity)}" aria-label="${
        esc(tt('NotifySeverity'))} ${code}">${options}</select></td></tr>`;
  }

  const sortTh = (key, sort) => `<th scope="col" aria-sort="${sort === 'text' ? 'ascending' : 'none'}"><button ` +
    `type="button" class="no-lock notify-sort" data-notify-sort="${sort}">${esc(tt(key))}</button>${help(key)}</th>`;
  // The fault selection rows `rows` ({code, text, severity, enabled, notify}) in the order of column `key` (code, text,
  // default, send, notify; severities in SEVERITIES order, sending first), reversed by `descending`; ties by text
  // (Polish collation), then code.  Returns a new array.
  function codeOrder(rows, key = 'text', descending = false) {
    const rank = s => SEVERITIES.indexOf(s);
    const by = { code: r => r.code, text: r => r.text, default: r => rank(r.severity), send: r => (r.enabled ? 0 : 1),
      notify: r => rank(r.notify) };
    const pick = by[key] || by.text;
    const cmp = (a, b) => (typeof a === 'number' ? a - b : String(a).localeCompare(String(b), 'pl'));
    const tie = (a, b) => cmp(a.text, b.text) || cmp(a.code, b.code);
    return [...rows].sort((a, b) => (descending ? -1 : 1) * (cmp(pick(a), pick(b)) || tie(a, b)));
  }
  // The fault selection: one card per default severity (critical, error, warning) with only its selectable
  // entries, sorted by text; a severity without entries has no card.  The wrapper names the codes key (refusals)
  // and carries one heading with the CodesTitle help (the products' help of the whole fault selection).
  function codesCards(status, catalog) {
    const k = status.page.keys;
    const codes = status.settings[k.codes] || {};
    const head = sortTh('Code', 'code') + sortTh('Text', 'text') + sortTh('DefaultSeverity', 'default') +
      sortTh('Send', 'send') + sortTh('NotifySeverity', 'notify');
    const entries = (catalog || []).filter(entry => entry.selectable);
    const cards = SEVERITIES.map(sev => {
      const rows = codeOrder(entries.filter(entry => entry.severity === sev)).map(entry => codeRow(entry, codes));
      const key = `Codes${cap(sev)}`;
      return rows.length ? card(key, table(tt(key), head, rows.join('')), ` data-notify-codes="${sev}"`) : '';
    }).join('');
    return `<div data-notify-field="${esc(k.codes)}"><div class="section-heading"><div><h2>${esc(tt('CodesTitle'))}${
      help('CodesTitle')}</h2></div></div>${cards}</div>`;
  }
  // The sub-tab bar of the page: settings (general, severities, queue, log, test) and the fault categories.
  function tabsHtml(current = 'settings') {
    return `<div class="chips notify-tabs" role="tablist" aria-label="${esc(tt('Tabs'))}">${TABS.map(([id, key]) =>
      `<button type="button" class="no-lock" role="tab" id="notify-tab-${id}" aria-controls="notify-panel-${id}" ` +
      `aria-selected="${id === current}" tabindex="${id === current ? 0 : -1}" data-notify-tab="${id}">${
        esc(tt(key))}</button>`).join('')}</div>`;
  }
  // A fault of the queue or the log: code and source.
  const faultName = item => esc(item.source ? `${item.code} [${item.source}]` : item.code);
  // The queue card: reason text per reason, send time from dueMs or "nieznany".
  function queueCard(queue) {
    const head = th('Fault') + th('Severity') + th('Reason') + th('Due');
    const rows = (queue || []).map(item => `<tr><td>${faultName(item)}</td><td>${entryKind(item)}</td><td>${
      esc(tt(`Reason${cap(item.reason)}`))}</td><td>${esc(typeof item.dueMs === 'number' ? timeText(item.dueMs)
      : tt('DueUnknown'))}</td></tr>`).join('');
    return card('QueueTitle', rows ? table(tt('QueueTitle'), head, rows)
      : `<p class="notify-empty">${esc(tt('QueueEmpty'))}</p>`, ' data-notify-queue');
  }
  // The answer of a log entry: outcome, error and the hints of recipients that did not get it.
  function answerText(entry) {
    const hints = (entry.recipients || []).filter(item => item.status !== 'sent')
      .map(item => `${item.id ?? ''}: ${item.status ?? ''} ${item.hint ?? ''} ${item.detail ?? ''}`.trim());
    return esc([outcomeText(entry.outcome, entry.channel), errorText(entry.error), ...hints].filter(Boolean)
      .join('; '));
  }
  // The log card: every entry the device keeps (page.logEntries); the channel column only with channels.
  function logCard(status) {
    const channels = status.page.channels;
    const head = th('Time') + th('Severity') + th('Recipient') + (channels ? th('LogChannel') : '') + th('Faults') +
      th('Text') + th('Ref') + th('AnswerCol');
    const rows = (status.log || []).slice(0, status.page.logEntries).map(entry => `<tr><td>${
      esc(timeText(entry.atMs))}</td><td>${entryKind(entry)}</td><td>${esc(entry.recipient)}</td>${
      channels ? `<td>${esc(channelName(entry.channel))}</td>` : ''}<td>${
      (entry.faults || []).map(faultName).join('<br>')}</td><td>${esc(entry.text)}</td><td><code>${
      esc(entry.ref)}</code></td><td>${answerText(entry)}</td></tr>`).join('');
    const title = tt('LogTitle', { count: status.page.logEntries });
    return `<section class="card" data-notify-log><div class="section-heading"><div><h2>${esc(title)}${
      help('LogTitle')}</h2></div></div>${rows ? table(title, head, rows)
      : `<p class="notify-empty">${esc(tt('LogEmpty'))}</p>`}</section>`;
  }
  // The test form: with MQTT the line naming the saved recipient ('brak' when none), else the saved HTTPS channel.
  function testCard(status) {
    const [s, k, channel] = [status.settings, status.page.keys, chosenChannel(status)];
    const recipient = `<p data-notify-test-target>${esc(usesRecipientIds(channel)
      ? tt('TestTarget', { recipient: s[k.recipient] || tt('None') })
      : tt('TestChannel', { channel: channelName(channel) }))}</p>`;
    return `<form class="card needs-auth" id="notify-test-form"${authAttr()}><div class="section-heading"><div><h2>${
      esc(tt('TestTitle'))}${help('TestTitle')}</h2><p>${esc(tt('TestText', { name: s[k.name] }))}</p></div></div>${
      recipient}<div class="notify-actions"><span class="msg" id="notify-test-result" role="status" ` +
      `aria-live="polite"></span><button type="submit" class="primary">${esc(tt('TestSend'))}</button>${
        help('TestSend')}</div></form>`;
  }
  // A part of the sub-tab `tab`; `first` carries the tabpanel id (the tab's aria-controls target).
  const panel = (tab, current, html, first = false) => `<div data-notify-panel="${tab}"${first
    ? ` id="notify-panel-${tab}" role="tabpanel" aria-labelledby="notify-tab-${tab}"` : ''}${
    tab === current ? '' : ' hidden'}>${html}</div>`;
  // The page content: warnings, the sub-tabs, then the settings part (path, general and severity cards, queue, log,
  // test form) or the categories part (the fault selection).  One settings form holds the fields of both parts
  // (the page adds its save bar at its end), so a save sends both.
  function pageHtml(status, catalog, current = 'settings') {
    return `<div data-notify-warnings>${warningsHtml(status.warnings, (status.path || {}).channel)}</div>` +
      tabsHtml(current) + panel('settings', current, pathCard(status), true) +
      `<form class="notify-form needs-auth" id="notify-form" novalidate${authAttr()}>` +
      panel('settings', current, generalCard(status) + severityCard(status)) +
      panel('categories', current, codesCards(status, catalog), true) + '</form>' +
      panel('settings', current, queueCard(status.queue) + logCard(status) + testCard(status));
  }
  // The settings key names this page may send: page.keys and, with channels, page.channelKeys (+ Clear flags).
  function allowedKeys(page) {
    const keys = new Set(Object.values(page.keys || {}));
    if (!page.budget) keys.delete(page.keys.segments);
    if (page.channels && page.channelKeys) {
      const ck = page.channelKeys;
      for (const [member, name] of Object.entries(ck)) if (!member.endsWith('Suffix')) keys.add(name);
      for (const member of PROTECTED) keys.add(`${ck[member]}${ck.clearSuffix}`);
    }
    return keys;
  }
  // How a global field goes into the body: switches as booleans (a Clear flag only when on), number fields as
  // numbers, a protected value only when typed (the number also when edited to empty: a removal, contract §31),
  // other text trimmed.
  function globalField(body, input) {
    const data = input.dataset || {};
    const text = String(input.value ?? '').trim();
    if ('notifyClear' in data) {
      if (input.checked) body[input.name] = true;
    } else if (input.type === 'checkbox') body[input.name] = Boolean(input.checked);
    else if (data.notifyProtected === 'szybkismsNumber') {
      if ('notifyEdited' in data) body[input.name] = text;
    } else if (data.notifyProtected) {
      if (text) body[input.name] = text;
    } else if (input.type === 'number' || data.notifyKind === 'number') body[input.name] = Number(input.value);
    else body[input.name] = text;
  }
  // Puts one field of the severity table into the entry of its severity (minutes on the page, seconds in the API).
  function severityField(entry, key, input) {
    const value = String(input.value || '').trim();
    if (key === 'enabled') entry.enabled = Boolean(input.checked);
    else if (key === 'window') entry.window = value;
    else if (key === 'windows') (entry.windows = entry.windows || []).push(value);
    else if (key === 'dailyCap') entry.dailyCap = Number(input.value);
    else entry[key === 'gatherMin' ? 'gatherS' : 'repeatS'] = Math.round(Number(input.value) * SECONDS_PER_MINUTE);
  }
  // The settings body from the form's fields (each with name or data-notify-* attributes, value, checked, dataset):
  // only names of page.keys / page.channelKeys, severity objects, every code with its switch and severity (codes of
  // rows the filter hides are still sent: the codes replace the stored ones whole).
  // Whether a code field holds its catalogue default (`data-notify-default`); a field without one counts as changed.
  function codeFieldDefault(data, input) {
    if (data.notifyDefault === undefined) return false;
    return data.notifyCodeField === 'enabled' ? String(Boolean(input.checked)) === data.notifyDefault
      : input.value === data.notifyDefault;
  }
  // The settings body: every global and severity field, and `codes` with only the rows that differ from their
  // catalogue default (an empty object when none differs: the server replaces the stored changes whole).
  function formBody(fields, page) {
    const allowed = allowedKeys(page);
    const severities = {};
    const codes = {};
    const changed = new Set();
    let codeFields = false;
    const body = {};
    for (const input of fields) {
      const data = input.dataset || {};
      if (data.notifySeverity) {
        severities[data.notifySeverity] = severities[data.notifySeverity] || {};
        severityField(severities[data.notifySeverity], data.notifySeverityField, input);
      } else if (data.notifyCode) {
        codeFields = true;
        if (!codeFieldDefault(data, input)) changed.add(data.notifyCode);
        const entry = codes[data.notifyCode] = codes[data.notifyCode] || {};
        if (data.notifyCodeField === 'enabled') entry.enabled = Boolean(input.checked);
        else entry.severity = input.value;
      } else if (input.name && allowed.has(input.name)) globalField(body, input);
    }
    if (Object.keys(severities).length) body[page.keys.severities] = severities;
    if (codeFields) {
      body[page.keys.codes] = Object.fromEntries(Object.entries(codes).filter(([code]) => changed.has(code)));
    }
    return body;
  }
  // The check body: {channel, <the chosen channel's credentials>} (a protected value only when typed).
  function checkBody(fields, page) {
    const ck = page.channelKeys;
    const select = fields.find(input => input.name === ck.channel);
    const channel = select ? select.value : '';
    const names = (CHECK_KEYS[channel] || []).map(member => ck[member]);
    const values = {};
    for (const input of fields) if (names.includes(input.name)) globalField(values, input);
    return { channel, ...values };
  }
  // The check result line from `{ok, detail}`.
  function checkResult(answer) {
    const [ok, detail] = [Boolean(answer && answer.ok), (answer && answer.detail) || ''];
    return { text: tt(`${ok ? 'CheckOk' : 'CheckFailed'}${detail ? '' : 'Short'}`, { detail }), ok };
  }
  // Whether the saved HTTPS channel has its credentials (the `<key><setSuffix>` flags); MQTT always.
  function channelConfigured(status) {
    const channel = chosenChannel(status);
    if (usesRecipientIds(channel)) return true;
    const ck = status.page.channelKeys;
    const set = member => Boolean(status.settings[`${ck[member]}${ck.setSuffix}`]);
    return channel === 'szybkisms' ? set('szybkismsToken') && set('szybkismsNumber')
      : set('pushoverToken') && set('pushoverUser');
  }
  // The text of a test refused at its recipient: an HTTPS channel without credentials says what it lacks.
  function testRefusal(status, message) {
    return channelConfigured(status) ? message
      : tt('TestRefusedChannel', { channel: channelName(chosenChannel(status)) });
  }
  // The repeat rule min/max cannot express (0 = never, else at least 15 min): the text key, '' when it passes.
  function repeatProblem(minutes) {
    const value = Number(minutes);
    return String(minutes).trim() !== '' && value > 0 && value < LIMITS.repeatMinMin ? 'notifyRepeatRule' : '';
  }
  // Whether a fault selection row is hidden by the filter value ('' = all).
  // The sub-tab of an address hash part (`kategorie` → categories, anything else → settings), and the reverse.
  const tabOfHash = extra => (Object.entries(TAB_HASH).find(([, part]) => part === extra) || ['settings'])[0];
  const hashOfTab = tab => TAB_HASH[tab] || '';
  // The count for setBadge: the warnings of a notifier status, null at zero.
  const navCount = status => (Array.isArray(status && status.warnings) && status.warnings.length) || null;
  // The test result once the log entry `id` is final, null while it is pending or absent.
  function testResult(status, id) {
    const entry = ((status && status.log) || []).find(item => item.id === id);
    if (!entry || entry.outcome === 'pending') return null;
    return { text: tt('TestResult', { outcome: outcomeText(entry.outcome, entry.channel) }),
      ok: entry.outcome === 'sent' };
  }
  // Follows a test until its log entry is final: reads every `stepMs` for at most `limitMs` (a failed read is retried
  // at the next step).  Resolves testResult(), or null without an answer in time.
  async function followTest(id, { read, wait, stepMs, limitMs }) {
    for (let waited = 0; waited <= limitMs; waited += stepMs) {
      await wait(stepMs);
      const outcome = testResult(await read().catch(() => null), id);
      if (outcome) return outcome;
    }
    return null;
  }

  return { channelFields, checkBody, checkResult, chosenChannel, codeOrder, esc, fixedTopic, followTest, formBody,
    hashOfTab, logCard, navCount, pageHtml, pathCard, queueCard, recipientLine, repeatProblem, tabOfHash, tabsHtml,
    testRefusal, testResult, usesRecipientIds, warningsHtml, windowList, windowsAfter, windowsOf };
})();

if (typeof module !== 'undefined') module.exports = notifyView;
