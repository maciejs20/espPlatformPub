// Page script of the fixture product (docs/contract.md section 12): the section table, its pages and texts only;
// everything else comes from util.js and shell.js.  Shows an object list with search, chips and switches, a sheet
// with a form, a form with the save bar, toasts, the login state of GET /api/auth and the shared notifier page.  Page
// thread only.
'use strict';

// Sample objects of the list page (no device route: the fixture has no objects of its own).
var FIX_OBJECTS = [
  { id: 'DOUT1', name: 'Światło salon', kind: 'light', shown: true },
  { id: 'DOUT2', name: 'Światło kuchnia', kind: 'light', shown: true },
  { id: 'DOUT3', name: 'Lampa ogród z bardzo długą nazwą obiektu', kind: 'light', shown: false },
  { id: 'ROL1', name: 'Roleta sypialnia', kind: 'blind', shown: true },
  { id: 'ROL2', name: 'Roleta biuro', kind: 'blind', shown: false },
  { id: 'TEMP1', name: 'Temperatura salon', kind: 'sensor', shown: true },
];
var FIX_KINDS = { all: 'Wszystkie', light: 'Światła', blind: 'Rolety', sensor: 'Czujniki' };
var fix = { kind: 'all', text: '', dirty: () => false };

// The shell's beforeLeave hook: leaving a form with unsaved changes asks first.
function fixBeforeLeave() {
  if (!fix.dirty()) return true;
  return ask({ title: 'Niezapisane zmiany', body: ['Wyjść bez zapisywania zmian?'], ok: 'Wyjdź', danger: true });
}

// Closing or reloading the page with unsaved changes: the browser asks.
window.addEventListener('beforeunload', e => {
  if (fix.dirty()) e.preventDefault();
});

// Session-style login of the shared login (contract 4.1): the cookie carries it, every change sends the CSRF header.
setRequestAuth({ header: () => '', refused: () => {}, hint: '', headers: () => ({ 'X-Requested-With': 'fetch' }) });

// Reads GET /api/auth and hands it to the shell.
async function fixCheckAuth() {
  try {
    setAccess(await api('/api/auth'));
  } catch (e) {
    toast(e.message, 'err');
  }
}

// The shell's login hook: POST /api/login; true when the device accepted the password.
async function fixLogin(password) {
  try {
    await api('/api/login', { method: 'POST', body: { password } });
    return true;
  } catch {
    return false;
  }
}

// The shell's logout hook: POST /api/logout, then the new state.
async function fixLogout() {
  try {
    await api('/api/logout', { method: 'POST' });
  } catch (e) {
    toast(e.message, 'err');
  }
  fixCheckAuth();
}

// Objects matching the search text and the chip.
function fixFiltered() {
  const t = fix.text.trim().toLowerCase();
  return FIX_OBJECTS.filter(o => (fix.kind === 'all' || o.kind === fix.kind) &&
    (!t || o.name.toLowerCase().includes(t) || o.id.toLowerCase().includes(t)));
}

// Number of objects of kind `k` ('all': every object).
function fixCount(k) {
  return FIX_OBJECTS.filter(o => k === 'all' || o.kind === k).length;
}

// The chips with their counts.
function fixChips() {
  return h('div', { class: 'chips', role: 'group', 'aria-label': 'Typ obiektu' }, ...Object.entries(FIX_KINDS).map(
    ([k, label]) => h('button', { type: 'button', 'aria-pressed': String(fix.kind === k), onclick: () => {
      fix.kind = k;
      fixDrawList();
    } }, label, h('span', { class: 'count', text: String(fixCount(k)) }))));
}

// One list row: the button opening the sheet and the switch saving at once.
function fixRow(o) {
  const sw = h('input', { type: 'checkbox', role: 'switch', 'aria-label': `Pokaż w Domu: ${o.name}` });
  sw.checked = o.shown;
  sw.addEventListener('change', () => {
    o.shown = sw.checked;
    toast(o.shown ? `Pokazano: ${o.name}` : `Ukryto: ${o.name}`);
  });
  return h('div', { class: 'list-row needs-auth' },
    h('button', { type: 'button', onclick: () => fixEdit(o) },
      h('span', { class: 'row-name', text: o.name }), h('span', { class: 'row-id', translate: 'no', text: o.id })),
    h('label', { class: 'row-switch' }, sw));
}

// Redraws the rows (the search field and chips stay, so the focus is kept).
function fixDrawList() {
  for (const b of $$('#obj-card .chips button')) {
    b.setAttribute('aria-pressed', String(b.textContent.startsWith(FIX_KINDS[fix.kind])));
  }
  const rows = fixFiltered().map(fixRow);
  const empty = h('p', { class: 'msg', text: 'Brak pasujących obiektów.' });
  $('#obj-rows').replaceChildren(...(rows.length ? rows : [empty]));
}

// The edit sheet of object `o`: name field with its error inside; Save checks and toasts.
function fixEdit(o) {
  const input = h('input', { id: 'edit-name', name: 'name', value: o.name, maxlength: '40', autocomplete: 'off',
    'aria-describedby': 'edit-name-hint edit-name-err' });
  const err = h('p', { class: 'msg err', id: 'edit-name-err' });
  const field = h('div', { class: 'field' }, h('label', { for: 'edit-name', text: 'Nazwa' }), input,
    h('p', { class: 'hint', id: 'edit-name-hint', text: 'Do 40 znaków.' }), err);
  openSheet({ title: o.id, body: [field],
    actions: [{ id: 'cancel', label: 'Anuluj' }, { id: 'save', label: 'Zapisz', primary: true }],
    onAction: id => {
      if (id !== 'save') return true;
      if (!input.value.trim()) {
        err.textContent = 'Podaj nazwę.';
        input.setAttribute('aria-invalid', 'true');
        return false;
      }
      o.name = input.value.trim();
      fixDrawList();
      toast('Zapisano');
      return true;
    } });
}

// Builds the object list page once.
function fixBuildList() {
  $('#obj-card').append(searchField('obj-search', text => {
    fix.text = text;
    fixDrawList();
  }), fixChips(), h('div', { id: 'obj-rows' }));
  fixDrawList();
}

// Builds the settings form with its save bar: help button in the bar, status line at rest, sticky only while a
// change is pending, restart label (the name takes effect after a restart).
function fixBuildSettings() {
  const name = h('input', { id: 'set-name', name: 'hostname', value: 'urzadzenie', autocomplete: 'off', spellcheck: 'false',
    'aria-describedby': 'set-name-hint' });
  // The help button changes nothing, so the session lock lets it through ([data-no-lock], contract 12.4).
  const help = h('button', { type: 'button', class: 'quiet', 'data-no-lock': '', 'aria-controls': 'set-name-hint',
    'aria-label': 'Pomoc', text: '?', onclick: () => { $('#set-name-hint').hidden = !$('#set-name-hint').hidden; } });
  const bar = saveBar({ onSave: () => Promise.resolve(true), onCancel: () => { name.value = 'urzadzenie'; },
    help, status: true, stickyWhenDirty: true });
  bar.setStatus('Ostatni zapis: bez zmian od uruchomienia.');
  name.addEventListener('input', () => bar.setDirty(true, { changed: ['Nazwa urządzenia'], restart: true }));
  fix.dirty = () => bar.el.classList.contains('dirty');
  $('#set-form').append(h('div', { class: 'field' }, h('label', { for: 'set-name', text: 'Nazwa urządzenia' }), name,
    h('p', { class: 'hint', id: 'set-name-hint', text: 'Litery, cyfry i myślnik.' })), bar.el);
}

// The shared notifier page (docs/contract.md §31 page) in its section; the badge counts the notifier warnings.
var fixNotify = notifyPage.mount($('#notify-page'), { status: '/api/notify',
  onStatus: status => setBadge('notify', notifyView.navCount(status)) });

// The shell's onShow hook: the notifier page refreshes only while its section is on show.
function fixOnShow(id) {
  if (id === 'notify') fixNotify.show();
  else fixNotify.hide();
}

defineSections([
  { id: 'overview', label: 'Przegląd', icon: 'overview', place: 'tab' },
  { id: 'objects', label: 'Obiekty', icon: 'list', place: 'tab' },
  { id: 'settings', label: 'Ustawienia', icon: 'gear', place: 'tab', session: true },
  { id: 'network', label: 'Sieć', icon: 'plug', place: 'tab' },
  { id: 'system', label: 'System', icon: 'wrench', place: 'more', session: true },
  { id: 'notify', label: pageText('notifyPage'), icon: 'bell', place: 'more' },
  { id: 'log', label: 'Dziennik', icon: 'chip', place: 'more' },
], { login: fixLogin, logout: fixLogout, beforeLeave: fixBeforeLeave, onShow: fixOnShow });
fixBuildList();
fixBuildSettings();
// Two unread log lines: the badge of a "more" entry (setBadge, contract 12.3).
setBadge('log', 2);
$('#restart').addEventListener('click', async () => {
  if (await ask({ title: 'Uruchomić ponownie?', body: ['Urządzenie będzie niedostępne przez kilka sekund.'],
    ok: 'Uruchom ponownie', danger: true })) toast('Polecenie wysłane');
});
fixCheckAuth();
