// The shared page "Powiadomienia" of the fault notifier (docs/contract.md §31, sms-alerts.md §GUI), behaviour part:
// reads the status (with the product's `page` facts) and the catalogue, draws them through notify_view.js, refreshes
// the live parts while shown, saves the settings through the shell's save bar, follows a test message and runs the
// channel check.  Reads need no login; the change forms are `.needs-auth` (shell §12.4: a tap without a session opens
// the login sheet), and api() retries a request answered 401 after a login.  Loaded after util.js, shell.js and
// notify_view.js.  Tested under Node with test/web/support/fake_dom.js (test/web/notify_page_test.js).
'use strict';

// Steps of the test follow (source SMS_FOLLOW_MS) and the receiver's answer wait the follow adds when the product
// waits for answers (notify_transport answer timeout, 90 s); without answers the entry is final after the broker's
// acknowledgement, which the follow allows two status periods for.
var NOTIFY_FOLLOW_STEP_MS = 2000;
var NOTIFY_ANSWER_WAIT_MS = 90000;

var notifyPage = (() => {
  // HTTP status of a notifier that has not started yet (api_notify.cpp: 503 before the first published state).
  const NOT_READY = 503;

  // Creates the page in `section` (the product's section or an element inside it).  `o.status`: path of the GET
  // status route (the other routes come from its `page` member); `o.helpButton(key)`: optional, returns the
  // product's help element for a field key or null; `o.onStatus(status)`: optional, called with every status read
  // (e.g. setBadge with notifyView.navCount).  `o.env`: optional {setTimeout, clearTimeout, visible()} for tests.
  // Returns {show(), hide()}.
  function mount(section, o = {}) {
    // The browser's timers called unbound (a method call on env would be an illegal invocation).
    const env = Object.assign({ setTimeout: (fn, ms) => setTimeout(fn, ms), clearTimeout: id => clearTimeout(id),
      visible: () => typeof document.visibilityState !== 'string' || document.visibilityState !== 'hidden' }, o.env);
    const st = { shown: false, data: null, catalog: null, timer: 0, dirty: false, bar: null, drawn: false,
      sort: {}, tab: 'settings' };
    // Default order of every fault table: by text, ascending.
    const DEFAULT_SORT = { key: 'text', descending: false };

    // The settings form, or null before the first draw.
    const form = () => $('#notify-form', section);

    // Marks the form edited (the save bar shows Save; the periodic refresh keeps the form).
    function setDirty(on) {
      st.dirty = on;
      if (st.bar) st.bar.setDirty(on);
    }

    // Puts the product's help elements into the placeholders under `root`.
    function fillHelp(root) {
      if (typeof o.helpButton !== 'function') return;
      for (const slot of $$('[data-notify-help]', root)) {
        const el = o.helpButton(slot.getAttribute('data-notify-help'));
        if (el && !slot.firstChild) slot.append(el);
      }
    }

    // Draws the whole page from the last status and adds the save bar at the end of the form.
    function drawAll() {
      section.innerHTML = notifyView.pageHtml(st.data, st.catalog, st.tab);
      st.bar = saveBar({ form: 'notify-form', onSave: save, status: true });
      form().append(st.bar.el);
      fillHelp(section);
      applySort();
      st.dirty = false;
      st.drawn = true;
    }

    // Replaces the element `sel` with fresh HTML (the warnings, path, queue and log cards).
    function replace(sel, html) {
      const old = $(sel, section);
      if (!old) return;
      const box = document.createElement('div');
      box.innerHTML = html;
      const fresh = box.firstChild;
      old.replaceWith(fresh);
      fillHelp(fresh);
    }

    // Refreshes only the live parts: warnings, path, queue, log and today's counts; the form stays as it is.
    function drawLive() {
      const d = st.data;
      replace('[data-notify-warnings]', `<div data-notify-warnings>${notifyView.warningsHtml(d.warnings,
        (d.path || {}).channel)}</div>`);
      replace('[data-notify-path]', notifyView.pathCard(d));
      replace('[data-notify-queue]', notifyView.queueCard(d.queue));
      replace('[data-notify-log]', notifyView.logCard(d));
      const cells = $$('td.num', $(`[data-notify-field="${d.page.keys.severities}"]`, section) || section);
      ['critical', 'error', 'warning'].forEach((sev, i) => {
        if (cells[i]) cells[i].textContent = String((d.today || {})[sev] || 0);
      });
    }

    // Shows one line instead of the page before its first draw: the "starting" text, or a read error.
    function drawLine(text, kind = '') {
      const cls = kind ? `msg ${kind}` : 'msg';
      section.innerHTML = `<p class="${cls}" role="status" aria-live="polite">${notifyView.esc(text)}</p>`;
      st.drawn = false;
    }

    // Arms the next refresh after one status period.
    function schedule() {
      env.clearTimeout(st.timer);
      st.timer = st.shown ? env.setTimeout(tick, STATUS_PERIOD_MS) : 0;
    }

    // One refresh: a read while the window is visible, then the next one.
    async function tick() {
      if (st.shown && env.visible()) await load(false);
      schedule();
    }

    // Reads the status (and the catalogue once) and draws: everything on `full` or the first time while the form is
    // unedited, else the live parts.  503 shows the starting line; other errors stay on the page's last state.
    async function load(full) {
      try {
        const data = await api(o.status);
        if (!st.catalog) st.catalog = (await api(data.page.routes.catalog)).catalog || [];
        st.data = data;
        if (o.onStatus) o.onStatus(data);
        if (!st.shown) return;
        if (!st.drawn || (full && !st.dirty)) drawAll();
        else drawLive();
      } catch (e) {
        if (!st.drawn) drawLine(e.status === NOT_READY ? pageText('notifyStarting') : e.message,
          e.status === NOT_READY ? '' : 'err');
        else st.bar.setStatus(e.message, 'err');
      }
    }

    // Removes the field marks of an earlier refusal.
    function clearMarks() {
      for (const el of $$('[aria-invalid]', section)) el.removeAttribute('aria-invalid');
      for (const el of $$('[data-notify-err]', section)) el.remove();
    }

    // Marks the field a 400 names: its control (by name, or the card of a whole table) gets aria-invalid and the
    // message below it.
    function markField(field, message) {
      const root = form() || section;
      const target = $(`[name="${field}"]`, root) || $(`[data-notify-field="${field}"]`, root);
      if (!target) return false;
      target.setAttribute('aria-invalid', 'true');
      const line = document.createElement('p');
      line.className = 'msg err';
      line.setAttribute('data-notify-err', '');
      line.textContent = message;
      (target.closest('.field') || target).append(line);
      if (target.focus) target.focus();
      return true;
    }

    // The form fields that go into a save.
    function saveFields() {
      return $$('input, select', form());
    }

    // The first field the browser finds invalid, null when every field is valid.
    function firstInvalid() {
      return saveFields().find(el => typeof el.checkValidity === 'function' && !el.checkValidity()) || null;
    }

    // Reports an invalid field where the user can see it: the form is `novalidate`, because the browser blocks the
    // submit without a word when the invalid field is in the hidden sub-tab.  Shows the field's sub-tab first.
    function reportInvalid(field) {
      const part = field.closest('[data-notify-panel]');
      if (part && part.hidden) showTab(part.getAttribute('data-notify-panel'));
      if (typeof field.reportValidity === 'function') field.reportValidity();
    }

    // Save of the save bar: an invalid field is reported and nothing is sent; else POST settings; success re-reads
    // and redraws, a refusal marks its field.  Returns success.
    async function save() {
      clearMarks();
      const invalid = firstInvalid();
      if (invalid) {
        reportInvalid(invalid);
        return false;
      }
      try {
        const answer = await api(st.data.page.routes.settings, { method: 'POST',
          body: notifyView.formBody(saveFields(), st.data.page) });
        setDirty(false);
        await load(true);
        if (st.bar) st.bar.setStatus(answer.message || '', 'ok');
        return true;
      } catch (e) {
        if (e.field) markField(e.field, e.message);
        st.bar.setStatus(e.message, 'err');
        return false;
      }
    }

    // A result line under the section.
    function line(id, text, kind) {
      const el = $(`#${id}`, section);
      if (el) setMsg(el, text, kind);
    }

    // Sends the test message and follows its log entry until it is final or the follow limit passed.
    async function sendTest(testForm) {
      const button = $('[type="submit"]', testForm);
      button.disabled = true;
      try {
        const answer = await api(st.data.page.routes.test, { method: 'POST', body: {} });
        line('notify-test-result', answer.message, '');
        const waits = st.data.settings[st.data.page.keys.awaitAnswer];
        const limitMs = waits ? NOTIFY_ANSWER_WAIT_MS + STATUS_PERIOD_MS : 2 * STATUS_PERIOD_MS;
        const outcome = await notifyView.followTest(answer.id, { read: () => api(o.status),
          wait: ms => new Promise(resolve => env.setTimeout(resolve, ms)), stepMs: NOTIFY_FOLLOW_STEP_MS, limitMs });
        if (!outcome) line('notify-test-result', pageText('notifyTestNoAnswer'), 'err');
        else line('notify-test-result', outcome.text, outcome.ok ? 'ok' : 'err');
      } catch (e) {
        const text = e.field === 'recipient' ? notifyView.testRefusal(st.data, e.message) : e.message;
        line('notify-test-result', text, 'err');
      } finally {
        button.disabled = false;
      }
    }

    // Checks the chosen HTTPS channel with the form's values (unsaved too): {ok, detail} beside the button.
    async function check(button) {
      clearMarks();
      button.disabled = true;
      try {
        const answer = await api(st.data.page.routes.check, { method: 'POST',
          body: notifyView.checkBody($$('input, select', form()), st.data.page) });
        const result = notifyView.checkResult(answer);
        line('notify-check-result', result.text, result.ok ? 'ok' : 'err');
      } catch (e) {
        if (!e.field || !markField(e.field, e.message)) line('notify-check-result', e.message, 'err');
      } finally {
        button.disabled = false;
      }
    }

    // The channel select changed: only that channel's fields and its recipient line.
    function showChannel(channel) {
      const box = $('#notify-channel-fields', section);
      box.innerHTML = notifyView.channelFields(st.data, channel);
      fillHelp(box);
      const recipient = $('#notify-recipient-line', section);
      if (recipient) recipient.innerHTML = notifyView.recipientLine(st.data, channel);
    }

    // The format select changed: a format with a fixed topic hides the prefix field (kept, still sent, not required)
    // and shows its topic; the generic format the reverse.
    function showFormat(format) {
      const topic = notifyView.fixedTopic(st.data, format);
      const prefix = $('#notify-prefix', section);
      const fixed = $('#notify-fixedTopic', section);
      if (!prefix || !fixed) return;
      prefix.closest('.field').hidden = Boolean(topic);
      if (topic) prefix.removeAttribute('required');
      else prefix.setAttribute('required', '');
      fixed.value = topic;
      fixed.closest('.field').hidden = !topic;
    }

    // Adds (index -1) or removes a window field of one severity's list and marks the form edited.
    function editWindows(list, index) {
      const values = $$('input', list).map(el => el.value);
      const max = Number(list.getAttribute('data-max'));
      const severity = list.getAttribute('data-notify-windows');
      const box = document.createElement('div');
      box.innerHTML = notifyView.windowList(severity, notifyView.windowsAfter(values, index, max), max);
      list.replaceWith(box.firstChild);
      setDirty(true);
    }

    // Reorders the rows of each fault table in place by its own sort (typed values and focus stay) and marks its
    // sorted header with aria-sort.
    function applySort() {
      for (const box of $$('[data-notify-codes]', section)) {
        const order = st.sort[box.getAttribute('data-notify-codes')] || DEFAULT_SORT;
        const rows = $$('[data-notify-row]', box);
        if (!rows.length) continue;
        const facts = rows.map(row => ({ row, code: row.getAttribute('data-notify-row'),
          text: row.getAttribute('data-notify-text'), severity: row.getAttribute('data-notify-row-severity'),
          enabled: Boolean(($('[data-notify-code-field="enabled"]', row) || {}).checked),
          notify: ($('[data-notify-code-field="severity"]', row) || {}).value }));
        rows[0].parentNode.append(...notifyView.codeOrder(facts, order.key, order.descending).map(f => f.row));
        for (const button of $$('[data-notify-sort]', box)) {
          const on = button.getAttribute('data-notify-sort') === order.key;
          button.parentNode.setAttribute('aria-sort', on ? (order.descending ? 'descending' : 'ascending') : 'none');
        }
      }
    }

    // Shows the sub-tab `tab` (its parts, aria-selected, roving tabindex) and puts it into the address hash
    // `#<section>[/kategorie]` without a new history entry; `focus` moves the focus to its tab.
    function showTab(tab, focus = false) {
      st.tab = tab;
      for (const part of $$('[data-notify-panel]', section)) {
        part.hidden = part.getAttribute('data-notify-panel') !== tab;
      }
      for (const button of $$('[data-notify-tab]', section)) {
        const on = button.getAttribute('data-notify-tab') === tab;
        button.setAttribute('aria-selected', String(on));
        button.setAttribute('tabindex', on ? '0' : '-1');
        if (on && focus) button.focus();
      }
      writeHash(tab);
    }

    // Puts the sub-tab into the address: `#<section>` or `#<section>/<part>` (replaceState, no history entry); the
    // section id comes from the mount element or the nearest enclosing element with data-section.
    function writeHash(tab) {
      const owner = section.closest ? section.closest('[data-section]') : null;
      const id = owner && owner.getAttribute('data-section');
      const canReplace = typeof history !== 'undefined' && typeof history.replaceState === 'function';
      if (!id || !canReplace) return;
      const extra = notifyView.hashOfTab(tab);
      history.replaceState(null, '', extra ? '#' + id + '/' + extra : '#' + id);
    }

    // Arrow keys, Home and End move between the sub-tabs (WAI-ARIA tabs pattern, automatic activation).
    function onKey(e) {
      const tab = e.target.closest ? e.target.closest('[data-notify-tab]') : null;
      if (!tab) return;
      const tabs = $$('[data-notify-tab]', section);
      const i = tabs.indexOf(tab);
      const next = { ArrowRight: i + 1, ArrowLeft: i - 1, Home: 0, End: tabs.length - 1 }[e.key];
      if (next === undefined) return;
      if (e.preventDefault) e.preventDefault();
      showTab(tabs[(next + tabs.length) % tabs.length].getAttribute('data-notify-tab'), true);
    }

    // A column header button: sorts by its column, a second click on the same column reverses the order.
    function sortBy(button) {
      const box = button.closest('[data-notify-codes]');
      if (!box) return;
      const sev = box.getAttribute('data-notify-codes');
      const key = button.getAttribute('data-notify-sort');
      const old = st.sort[sev] || DEFAULT_SORT;
      st.sort[sev] = { key, descending: key === old.key && !old.descending };
      applySort();
    }

    // Clicks inside the section: sub-tab, sort, window add/remove, channel check.
    function onClick(e) {
      const t = e.target.closest ? e.target : null;
      if (!t) return;
      const tab = t.closest('[data-notify-tab]');
      const add = t.closest('[data-notify-window-add]');
      const remove = t.closest('[data-notify-window-remove]');
      const checkButton = t.closest('#notify-check');
      const sort = t.closest('[data-notify-sort]');
      if (tab) showTab(tab.getAttribute('data-notify-tab'));
      else if (sort) sortBy(sort);
      else if (add) editWindows(add.closest('[data-notify-windows]'), -1);
      else if (remove) {
        editWindows(remove.closest('[data-notify-windows]'), Number(remove.getAttribute('data-notify-window-remove')));
      } else if (checkButton) check(checkButton);
    }

    // Edits inside the settings form: the form is dirty; an edited number is marked (sent, also empty: a removal);
    // the repeat cells get the 0-or-15-minutes rule.
    function onInput(e) {
      const t = e.target;
      if (!t.closest || !t.closest('#notify-form')) return;
      if (t.getAttribute('data-notify-protected') === 'szybkismsNumber') t.setAttribute('data-notify-edited', '');
      if (t.getAttribute('data-notify-severity-field') === 'repeatMin' && t.setCustomValidity) {
        const problem = notifyView.repeatProblem(t.value);
        t.setCustomValidity(problem ? pageText(problem) : '');
      }
      setDirty(true);
    }

    // A changed select or switch: the channel select redraws the channel part, the format select switches the
    // prefix and the fixed topic; any change marks the form.
    function onChange(e) {
      if (e.target.id === 'notify-channel') showChannel(e.target.value);
      if (e.target.id === 'notify-mqttFormat') showFormat(e.target.value);
      onInput(e);
    }

    // The test form is sent by its own submit (the settings form's submit is the save bar's).
    function onSubmit(e) {
      if (e.target.id !== 'notify-test-form') return;
      e.preventDefault();
      sendTest(e.target);
    }

    section.addEventListener('click', onClick);
    section.addEventListener('input', onInput);
    section.addEventListener('change', onChange);
    section.addEventListener('submit', onSubmit);
    section.addEventListener('keydown', onKey);

    return {
      // Shows the page: reads and draws now (everything unless the form holds edits), then refreshes every period.
      // `extra`: the address hash part after the section id (`kategorie` opens the categories sub-tab); without it
      // the part is read from the address.
      async show(extra) {
        st.shown = true;
        const part = typeof extra === 'string' ? extra
          : String((typeof location !== 'undefined' && location.hash) || '').replace(/^#/, '').split('/').slice(1)
            .join('/');
        st.tab = notifyView.tabOfHash(part);
        if (st.drawn) showTab(st.tab);
        await load(true);
        schedule();
      },
      // Stops the refresh; the drawn page and its edits stay.
      hide() {
        st.shown = false;
        env.clearTimeout(st.timer);
        st.timer = 0;
      },
    };
  }

  return { mount };
})();

if (typeof module !== 'undefined') module.exports = notifyPage;
