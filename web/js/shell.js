// Page shell of the shared device page (docs/mobile-ui.md, web/design.md): the product's section table, hash routing,
// the header with the access state, the bottom tab bar below 960 px and the side navigation from 960 px, the bottom
// sheet, and the session lock of change controls.  Uses util.js ($, $$, h, pageText, applyTheme, activeTab); knows no
// product: the product page script calls defineSections() once while the scripts load and setAccess() after each
// login check.  Runs on the page's single thread; every handler is short.
'use strict';

// Icons drawn from Lucide 0.460.0 (lucide-static, ISC licence, web/design.md "Icons"): outline icons on a 24 x 24
// view box, drawn with a 2 px round stroke and no fill (platform.css .icon).  Each value is one path: the circles and
// rects of the published file are written as arcs, the subpaths of its elements joined (0.38.0, op. 2026-11-22: one
// outline set for every product instead of the solid Font Awesome set).
//
// Lucide licence (ISC): Copyright (c) for portions of Lucide are held by Cole Bemis 2013-2022 as part of Feather
// (MIT). All other copyright (c) for Lucide are held by Lucide Contributors 2022.
// Permission to use, copy, modify, and/or distribute this software for any purpose with or without fee is hereby
// granted, provided that the above copyright notice and this permission notice appear in all copies.
// THE SOFTWARE IS PROVIDED "AS IS" AND THE AUTHOR DISCLAIMS ALL WARRANTIES WITH REGARD TO THIS SOFTWARE INCLUDING ALL
// IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS. IN NO EVENT SHALL THE AUTHOR BE LIABLE FOR ANY SPECIAL, DIRECT,
// INDIRECT, OR CONSEQUENTIAL DAMAGES OR ANY DAMAGES WHATSOEVER RESULTING FROM LOSS OF USE, DATA OR PROFITS, WHETHER IN
// AN ACTION OF CONTRACT, NEGLIGENCE OR OTHER TORTIOUS ACTION, ARISING OUT OF OR IN CONNECTION WITH THE USE OR
// PERFORMANCE OF THIS SOFTWARE.
// The comment after the opening brace survives web_strip.py (comments after code stay), so the stripped page keeps
// the copyright line and the licence name.
var SHELL_ICONS = { /* Lucide 0.460.0, ISC: (c) Cole Bemis 2013-2022 (Feather, MIT), Lucide Contributors 2022 */
  overview: 'M12 14l4-4M3.34 19a10 10 0 1 1 17.32 0',
  list: 'M3 12h.01M3 18h.01M3 6h.01M8 12h13M8 18h13M8 6h13',
  home: 'M15 21v-8a1 1 0 0 0-1-1h-4a1 1 0 0 0-1 1v8M3 10a2 2 0 0 1 .709-1.528l7-5.999a2 2 0 0 1 2.582 0l7 5.999A2 2' +
    ' 0 0 1 21 10v9a2 2 0 0 1-2 2H5a2 2 0 0 1-2-2z',
  warning: 'M21.73 18l-8-14a2 2 0 0 0-3.48 0l-8 14A2 2 0 0 0 4 21h16a2 2 0 0 0 1.73-3M12 9v4M12 17h.01',
  gear: 'M12.22 2h-.44a2 2 0 0 0-2 2v.18a2 2 0 0 1-1 1.73l-.43.25a2 2 0 0 1-2 0l-.15-.08a2 2 0 0 0-2.73.73l-.22.38a' +
    '2 2 0 0 0 .73 2.73l.15.1a2 2 0 0 1 1 1.72v.51a2 2 0 0 1-1 1.74l-.15.09a2 2 0 0 0-.73 2.73l.22.38a2 2 0 0 0 2.7' +
    '3.73l.15-.08a2 2 0 0 1 2 0l.43.25a2 2 0 0 1 1 1.73V20a2 2 0 0 0 2 2h.44a2 2 0 0 0 2-2v-.18a2 2 0 0 1 1-1.73l.4' +
    '3-.25a2 2 0 0 1 2 0l.15.08a2 2 0 0 0 2.73-.73l.22-.39a2 2 0 0 0-.73-2.73l-.15-.08a2 2 0 0 1-1-1.74v-.5a2 2 0 0' +
    ' 1 1-1.74l.15-.09a2 2 0 0 0 .73-2.73l-.22-.38a2 2 0 0 0-2.73-.73l-.15.08a2 2 0 0 1-2 0l-.43-.25a2 2 0 0 1-1-1.' +
    '73V4a2 2 0 0 0-2-2zM9 12a3 3 0 1 0 6 0a3 3 0 1 0 -6 0',
  plug: 'M12 22v-5M9 8V2M15 8V2M18 8v5a4 4 0 0 1-4 4h-4a4 4 0 0 1-4-4V8Z',
  chip: 'M6 4h12a2 2 0 0 1 2 2v12a2 2 0 0 1 -2 2h-12a2 2 0 0 1 -2 -2v-12a2 2 0 0 1 2 -2zM10 9h4a1 1 0 0 1 1 1v4a1 1' +
    ' 0 0 1 -1 1h-4a1 1 0 0 1 -1 -1v-4a1 1 0 0 1 1 -1zM15 2v2M15 20v2M2 15h2M2 9h2M20 15h2M20 9h2M9 2v2M9 20v2',
  memory: 'M6 19v-3M10 19v-3M14 19v-3M18 19v-3M8 11V9M16 11V9M12 11V9M2 15h20M2 7a2 2 0 0 1 2-2h16a2 2 0 0 1 2 2v1.' +
    '1a2 2 0 0 0 0 3.837V17a2 2 0 0 1-2 2H4a2 2 0 0 1-2-2v-5.1a2 2 0 0 0 0-3.837Z',
  wrench: 'M14.7 6.3a1 1 0 0 0 0 1.4l1.6 1.6a1 1 0 0 0 1.4 0l3.77-3.77a6 6 0 0 1-7.94 7.94l-6.91 6.91a2.12 2.12 0 0' +
    ' 1-3-3l6.91-6.91a6 6 0 0 1 7.94-7.94l-3.76 3.76z',
  more: 'M11 12a1 1 0 1 0 2 0a1 1 0 1 0 -2 0M18 12a1 1 0 1 0 2 0a1 1 0 1 0 -2 0M4 12a1 1 0 1 0 2 0a1 1 0 1 0 -2 0',
  search: 'M3 11a8 8 0 1 0 16 0a8 8 0 1 0 -16 0M21 21l-4.3-4.3',
  close: 'M18 6 6 18M6 6l12 12',
  'sun-moon': 'M12 8a2.83 2.83 0 0 0 4 4 4 4 0 1 1-4-4M12 2v2M12 20v2M4.9 4.9l1.4 1.4M17.7 17.7l1.4 1.4M2 12h2M20 1' +
    '2h2M6.3 17.7l-1.4 1.4M19.1 4.9l-1.4 1.4',
  lock: 'M5 11h14a2 2 0 0 1 2 2v7a2 2 0 0 1 -2 2h-14a2 2 0 0 1 -2 -2v-7a2 2 0 0 1 2 -2zM7 11V7a5 5 0 0 1 10 0v4',
  file: 'M15 2H6a2 2 0 0 0-2 2v16a2 2 0 0 0 2 2h12a2 2 0 0 0 2-2V7ZM14 2v4a2 2 0 0 0 2 2h4',
  'wave-square': 'M22 12h-2.48a2 2 0 0 0-1.93 1.46l-2.35 8.36a.25.25 0 0 1-.48 0L9.24 2.18a.25.25 0 0 0-.48 0l-2.35' +
    ' 8.36A2 2 0 0 1 4.49 12H2',
  bell: 'M6 8a6 6 0 0 1 12 0c0 7 3 9 3 9H3s3-2 3-9M10.3 21a1.94 1.94 0 0 0 3.4 0',
  qrcode: 'M4 3h3a1 1 0 0 1 1 1v3a1 1 0 0 1 -1 1h-3a1 1 0 0 1 -1 -1v-3a1 1 0 0 1 1 -1zM17 3h3a1 1 0 0 1 1 1v3a1 1 0' +
    ' 0 1 -1 1h-3a1 1 0 0 1 -1 -1v-3a1 1 0 0 1 1 -1zM4 16h3a1 1 0 0 1 1 1v3a1 1 0 0 1 -1 1h-3a1 1 0 0 1 -1 -1v-3a1 ' +
    '1 0 0 1 1 -1zM21 16h-3a2 2 0 0 0-2 2v3M21 21v.01M12 7v3a2 2 0 0 1-2 2H7M3 12h.01M12 3h.01M12 16v.01M16 12h1M21' +
    ' 12v.01M12 21v-1'
};

var SHELL_MAX_TABS = 4; // docs/mobile-ui.md §6: four main sections in the tab bar, the rest under "Więcej"
var SHELL_ID = /^[a-z][a-z0-9-]*$/;
var SHELL_SVG_NS = 'http://www.w3.org/2000/svg';
var SHELL_ICON_BOX = '0 0 24 24'; // the view box of every Lucide icon (SHELL_ICONS)
var SHELL_WIDE = '(min-width: 960px)'; // the desktop breakpoint of platform.css (contract 12.5)

// State of the shell: the declared table, the hooks, the entries with a section in the page, the access state and
// the advanced view (true without the product's advancedMode hook: nothing is hidden).
var shell = { table: [], hooks: {}, missing: new Set(), access: { passwordSet: false, loggedIn: false, setup: false },
  current: '', currentHash: '', sheet: null, sheetDone: null, sheetToken: 0, badges: new Map(), login: null,
  lockBar: null, advanced: true, groupOpen: new Map() };
// localStorage key of the advanced view choice: "1" on, "0" off, none = the product's default.
var SHELL_ADVANCED_KEY = 'advanced';
// Reserved hash of the skip link: it focuses main#content and never names a section (docs/mobile-ui.md).
var SHELL_CONTENT_ID = 'content';
// Badge counts above this show as "99+" (the tab is 44 px wide at most on a 360 px phone).
var SHELL_BADGE_MAX = 99;
// Controls inside a locked area that the lock never stops: household operation (.everyday) and controls that change
// nothing (help, show/hide, copy: .no-lock or [data-no-lock]); contract 12.3.
var SHELL_EXEMPT = '.everyday, .no-lock, [data-no-lock]';
var SHELL_LOCKED = '.needs-auth, [data-needs-auth]';
// Elements inside a locked area that count as change controls for the login bar (the ones lockClick() stops).
var SHELL_CONTROLS = 'button, a, input, select, textarea';

// Inline icon `name` of SHELL_ICONS as an <svg> hidden from screen readers (its text label is next to it).
function icon(name) {
  const d = SHELL_ICONS[name] || SHELL_ICONS.more;
  const svg = document.createElementNS(SHELL_SVG_NS, 'svg');
  svg.setAttribute('viewBox', SHELL_ICON_BOX);
  svg.setAttribute('aria-hidden', 'true');
  svg.setAttribute('class', 'icon');
  const path = document.createElementNS(SHELL_SVG_NS, 'path');
  path.setAttribute('d', d);
  svg.append(path);
  return svg;
}

// Checks the section table; throws on a table the page cannot show (too many tabs, bad or repeated id, bad place or
// group).  A getter `place`/`group` (0.35.0) is checked when it is read, at each render (entryPlace, entryGroup).
function checkSections(list) {
  const seen = new Set();
  for (const s of list) {
    if (!SHELL_ID.test(s.id || '')) throw new Error(`section id "${s.id}" must match ${SHELL_ID}`);
    if (seen.has(s.id)) throw new Error(`section id "${s.id}" repeated`);
    if (typeof s.place !== 'function' && s.place !== 'tab' && s.place !== 'more') {
      throw new Error(`section "${s.id}": place must be tab or more`);
    }
    if (s.group !== undefined && typeof s.group !== 'function' && typeof s.group !== 'string') {
      throw new Error(`section "${s.id}": group must be a string or a getter`);
    }
    seen.add(s.id);
  }
  const tabs = list.filter(s => s.place === 'tab').length;
  if (tabs > SHELL_MAX_TABS) throw new Error(`${tabs} tab sections, at most ${SHELL_MAX_TABS}`);
}

// Place of entry `s` now (`place` a string or a getter, 0.35.0): 'tab' or 'more'; a bad read value is logged and
// counts as 'more'.
function entryPlace(s) {
  const place = typeof s.place === 'function' ? s.place() : s.place;
  if (place === 'tab' || place === 'more') return place;
  console.error(`shell: section "${s.id}": place "${place}" read, must be tab or more`);
  return 'more';
}

// Group id of entry `s` now (`group` a string or a getter, 0.35.0); '' = no group (also a bad read value, logged).
function entryGroup(s) {
  const group = typeof s.group === 'function' ? s.group() : s.group;
  if (group === undefined || group === null || group === '') return '';
  if (typeof group === 'string') return group;
  console.error(`shell: section "${s.id}": group must be a string`);
  return '';
}

// The shown entries split by place: {tabs, more}; tab entries above SHELL_MAX_TABS (a getter place) are logged
// and shown as more entries.
function placedSections() {
  const tabs = [];
  const more = [];
  for (const s of visibleSections()) {
    if (entryPlace(s) === 'more') more.push(s);
    else if (tabs.length < SHELL_MAX_TABS) tabs.push(s);
    else {
      console.error(`shell: section "${s.id}": more than ${SHELL_MAX_TABS} tab sections, shown under more`);
      more.push(s);
    }
  }
  return { tabs, more };
}

// The section element of entry `id`, or null.
function sectionEl(id) {
  return document.querySelector(`section[data-section="${id}"]`);
}

// Entries on show now: shown() true (or absent), not an `advanced` entry while the advanced view is off, and a
// section in the page; a missing section is reported once.
function visibleSections() {
  return shell.table.filter(s => {
    if (s.advanced && !shell.advanced) return false;
    if (s.shown && !s.shown()) return false;
    if (sectionEl(s.id)) return true;
    if (!shell.missing.has(s.id)) {
      shell.missing.add(s.id);
      console.error(`shell: no <section data-section="${s.id}"> in the page`);
    }
    return false;
  });
}

// Declares the product's sections and hooks (one call while the scripts load); builds the shell once the page is
// parsed.  hooks: { beforeLeave(from, to) → bool|Promise, onShow(id, prev, extra), login(password) → Promise<bool>,
// logout(), lockBar() → {title, text, help} (0.11.0, the login bar), advancedMode() → {help, helpButton, defaultOn}
// (0.22.0, the advanced view switch), navGroups() → [{id, label, open}] (0.35.0, collapsible navigation groups),
// themeSheet() → {help, helpButton} (0.36.0, the theme button opens a sheet of five modes) }, each optional.
function defineSections(list, hooks = {}) {
  checkSections(list);
  shell.table = list.slice();
  shell.hooks = hooks;
  if (document.readyState === 'loading') document.addEventListener('DOMContentLoaded', startShell, { once: true });
  else startShell();
}

// True while the desktop layout is on (from 960 px, SHELL_WIDE).
function isWide() {
  return typeof matchMedia === 'function' && matchMedia(SHELL_WIDE).matches;
}

// Label of entry `s` for the wide view (`wide` true: side navigation, header from 960 px): labelWide (a string or a
// getter) when given, else label; the narrow view always takes label.
function entryLabel(s, wide) {
  if (!wide || !s.labelWide) return s.label;
  const text = typeof s.labelWide === 'function' ? s.labelWide() : s.labelWide;
  return text || s.label;
}

// A navigation link to entry `s` (icon above or beside its label, its badge when one is set); `wide` for the side
// navigation (labelWide).
function navLink(s, wide = false) {
  const label = entryLabel(s, wide);
  const a = h('a', { href: `#${s.id}`, 'data-id': s.id, class: 'nav-link' }, icon(s.icon),
    h('span', { text: label }));
  if (wide) a.setAttribute('data-wide', '');
  badgeLink(a, label, shell.badges.get(s.id));
  return a;
}

// Puts badge `n` (null = none; a count, or true = the flag "!", 0.35.0) on link `a` of label `label`: a .badge
// after the label and the count (or shellBadgeFlag) in aria-label.
function badgeLink(a, label, n) {
  const old = $('.badge', a);
  if (old) old.remove();
  if (n === null || n === undefined) {
    a.removeAttribute('aria-label');
    return;
  }
  let text = '!';
  let spoken = pageText('shellBadgeFlag');
  if (n !== true) {
    text = n > SHELL_BADGE_MAX ? `${SHELL_BADGE_MAX}+` : String(n);
    spoken = text;
  }
  a.append(h('span', { class: 'badge', 'aria-hidden': 'true', text }));
  a.setAttribute('aria-label', `${label} (${spoken})`);
}

// Shows badge `n` on the navigation entries of section `id` (tab, side entry, "Więcej" row): a count, or true for
// the flag "!" (0.35.0); null, 0 or false removes it.  The "Więcej" button of the tab bar and the summary of a closed
// group get a dot while one of their entries has a badge.
function setBadge(id, n) {
  const entry = shell.table.find(s => s.id === id);
  if (!entry) return;
  let value = Number.isFinite(n) && n > 0 ? Math.floor(n) : null;
  if (n === true) value = true;
  if (value === null) shell.badges.delete(id);
  else shell.badges.set(id, value);
  for (const a of $$(`.nav-link[data-id="${id}"]`)) badgeLink(a, entryLabel(entry, a.hasAttribute('data-wide')), value);
  moreDot();
  groupDots();
}

// The dot on the tab bar's "Więcej" button: on while a shown "more" entry has a badge; aria-label says so.
function moreDot() {
  const btn = $('#shell-bar .bar-more');
  if (!btn) return;
  const on = placedSections().more.some(s => shell.badges.has(s.id));
  btn.classList.toggle('has-badge', on);
  if (on) btn.setAttribute('aria-label', `${pageText('shellMore')} (${pageText('shellMoreBadge')})`);
  else btn.removeAttribute('aria-label');
}

// The product's navigation groups (hook navGroups, 0.35.0): [{id, label, open}], or null without the hook.
function navGroupList() {
  if (!shell.hooks.navGroups) return null;
  const list = shell.hooks.navGroups();
  return Array.isArray(list) ? list : [];
}

// True when group `g` is open: the user's toggle of this page's life, else its `open` default.
function groupOpen(g) {
  return shell.groupOpen.has(g.id) ? shell.groupOpen.get(g.id) : Boolean(g.open);
}

// Opens or closes the group element `el` (the property and the attribute, so the style and a redraw agree).
function setGroupEl(el, on) {
  el.open = on;
  if (on) el.setAttribute('open', '');
  else el.removeAttribute('open');
}

// A details.nav-group for group `g` holding `links`; a toggle is kept in shell memory (never stored) and applied to
// the same group in the other navigation.
function groupEl(g, links) {
  const el = h('details', { class: 'nav-group', 'data-group': g.id },
    h('summary', { class: 'nav-legend', text: g.label }), ...links);
  setGroupEl(el, groupOpen(g));
  el.addEventListener('toggle', () => {
    if (el.open === groupOpen(g)) return;
    shell.groupOpen.set(g.id, el.open);
    for (const other of $$(`details.nav-group[data-group="${g.id}"]`)) setGroupEl(other, el.open);
    groupDots();
  });
  return el;
}

// Navigation nodes of `entries` with groups `groups`: the entries without a (known) group first, then one group
// element per group with at least one entry, entries in table order; `link` makes an entry's link.
function groupedNodes(entries, groups, link) {
  const known = new Set(groups.map(g => g.id));
  const nodes = entries.filter(s => !known.has(entryGroup(s))).map(link);
  for (const g of groups) {
    const inside = entries.filter(s => entryGroup(s) === g.id);
    if (inside.length) nodes.push(groupEl(g, inside.map(link)));
  }
  return nodes;
}

// The dot on the summary of each closed group while one of its entries has a badge.
function groupDots() {
  for (const el of $$('details.nav-group')) {
    const on = !el.open && $$('.nav-link', el).some(a => shell.badges.has(a.dataset.id));
    $('summary', el).classList.toggle('has-badge', on);
  }
}

// Opens the group of entry `entry` (Q1 of the 0.35.0 design: the group holding the section shown on page load).
function openGroupOf(entry) {
  const id = entryGroup(entry);
  const groups = navGroupList();
  if (!id || !groups || !groups.some(g => g.id === id)) return;
  shell.groupOpen.set(id, true);
  for (const el of $$(`details.nav-group[data-group="${id}"]`)) setGroupEl(el, true);
  groupDots();
}

// Draws the side navigation and the tab bar from the entries on show.
function renderNav() {
  const { tabs, more } = placedSections();
  const groups = navGroupList();
  let side;
  if (groups) {
    // grouped (0.35.0): table order, ungrouped entries first, then the groups; place does not change the order
    const placed = new Set([...tabs, ...more]);
    side = groupedNodes(visibleSections().filter(s => placed.has(s)), groups, s => navLink(s, true));
  } else {
    side = tabs.map(s => navLink(s, true));
    // the desktop side navigation names its rest group by the product's text (R-17); the phone keeps "Więcej"
    if (more.length) {
      side.push(h('p', { class: 'nav-legend', text: pageText('shellNavRest') }), ...more.map(s => navLink(s, true)));
    }
  }
  // the advanced view switch closes the side navigation, under its last entry (0.22.0)
  if (shell.hooks.advancedMode) side.push(advancedSwitch('shell-advanced'));
  $('#shell-nav').replaceChildren(...side);
  const bar = tabs.map(s => navLink(s));
  // with the switch "Więcej" is always there: on the phone its sheet holds the switch
  if (more.length || shell.hooks.advancedMode) {
    bar.push(h('button', { type: 'button', class: 'nav-link bar-more', onclick: openMoreSheet },
      icon('more'), h('span', { text: pageText('shellMore') })));
  }
  $('#shell-bar').replaceChildren(...bar);
  moreDot();
  groupDots();
  markCurrent();
}

// Puts aria-current on the links of the section on show and on "Więcej" while a more entry is on show.
function markCurrent() {
  for (const a of $$('.nav-link')) {
    const on = a.dataset.id === shell.current ||
      (a.classList.contains('bar-more') && placedSections().more.some(s => s.id === shell.current));
    if (on) a.setAttribute('aria-current', 'page');
    else a.removeAttribute('aria-current');
  }
}

// The bottom sheet listing the "more" entries as large rows.
function openMoreSheet() {
  const nav = h('nav', { class: 'sheet-nav' }, ...moreRows());
  const body = [nav];
  // the advanced view switch sits under the rows; a change redraws the rows and keeps the sheet and the switch
  if (shell.hooks.advancedMode) {
    const row = advancedSwitch('shell-advanced-sheet');
    $('input', row).addEventListener('change', () => {
      nav.replaceChildren(...moreRows());
      groupDots();
    });
    body.push(row);
  }
  const done = openSheet({ title: pageText('shellMore'), body });
  groupDots();
  return done;
}

// The rows of the "Więcej" sheet: a link per `more` entry on show, grouped like the side navigation when the product
// has navGroups (0.35.0); a tap closes the sheet.
function moreRows() {
  const link = s => {
    const a = navLink(s);
    a.classList.add('sheet-link');
    a.addEventListener('click', () => closeSheet());
    return a;
  };
  const { more } = placedSections();
  const groups = navGroupList();
  return groups ? groupedNodes(more, groups, link) : more.map(link);
}

// Re-reads every shown(): redraws the navigation and leaves a section that is no longer shown.
function refreshSections() {
  renderNav();
  if (!visibleSections().some(s => s.id === shell.current)) return route();
  return Promise.resolve(true);
}

// Shows the section of the address hash (#id or #id/extra): unknown or empty → the first entry (replaceState);
// a refused beforeLeave puts the old address back.  Resolves true when the section changed or stayed.
async function route() {
  const raw = (location.hash || '').replace(/^#/, '');
  const [id, ...rest] = raw.split('/');
  if (id === SHELL_CONTENT_ID) return focusContent();
  const shown = visibleSections();
  if (!shown.length) return false;
  let entry = shown.find(s => s.id === id);
  let extra = rest.join('/');
  if (!entry) {
    entry = shown[0];
    extra = '';
    history.replaceState(null, '', `#${entry.id}`);
  }
  const prev = shell.current;
  if (prev && prev !== entry.id && shell.hooks.beforeLeave && !(await leaveAllowed(prev, entry.id))) {
    history.replaceState(null, '', `#${shell.currentHash}`);
    return false;
  }
  showSection(entry, prev, extra);
  return true;
}

// Asks the beforeLeave hook whether section `prev` may be left for `next`; a throw or rejection counts as "stay"
// and is logged (R04-31), so the address never shows a section that is not on show.
async function leaveAllowed(prev, next) {
  try {
    return Boolean(await shell.hooks.beforeLeave(prev, next));
  } catch (e) {
    console.error(`beforeLeave(${prev}): ${e && e.message ? e.message : e}`);
    return false;
  }
}

// The skip link (#content): focus to main#content, the section on show stays; resolves true.
function focusContent() {
  const main = $(`main#${SHELL_CONTENT_ID}`);
  if (main) {
    main.setAttribute('tabindex', '-1');
    main.focus();
  }
  return Promise.resolve(true);
}

// The header title: the label of the section on show for the view in effect (labelWide from 960 px).
function setTitle() {
  const entry = shell.table.find(s => s.id === shell.current);
  const title = $('#shell-title');
  if (entry && title) title.textContent = entryLabel(entry, isWide());
}

// Shows entry `entry`, hides the others, updates the header title, the links and activeTab; focus to the heading.
function showSection(entry, prev, extra) {
  shell.current = entry.id;
  shell.currentHash = extra ? `${entry.id}/${extra}` : entry.id;
  activeTab = entry.id;
  for (const s of shell.table) {
    const el = sectionEl(s.id);
    if (el) el.hidden = s.id !== entry.id;
  }
  setTitle();
  markCurrent();
  if (!prev) openGroupOf(entry);
  if (prev !== entry.id) {
    // the first route after load leaves the focus where the page starts (skip link, header, nav come first, D29)
    if (prev) focusHeading($('h1, h2', sectionEl(entry.id)));
    window.scrollTo(0, 0);
  }
  if (shell.hooks.onShow) shell.hooks.onShow(entry.id, prev, extra);
  refreshLockBar();
}

// Moves the focus to section heading `head` (null: nothing) on a section change.  data-shell-focus marks the
// programmatic focus so the style sheet draws no ring on it (D16); it goes when the heading loses the focus.
function focusHeading(head) {
  if (!head) return;
  head.setAttribute('tabindex', '-1');
  head.setAttribute('data-shell-focus', '');
  head.addEventListener('blur', () => head.removeAttribute('data-shell-focus'), { once: true });
  head.focus({ preventScroll: true });
}

// ---------------------------------------------------------------- bottom sheet

// Closes the open sheet (its promise resolves null).
function closeSheet() {
  if (shell.sheet && shell.sheet.open) shell.sheet.close('');
}

// The <dialog> of the sheet, made once.
function sheetEl() {
  if (shell.sheet) return shell.sheet;
  const dlg = h('dialog', { id: 'sheet', class: 'sheet', 'aria-labelledby': 'sheet-title' },
    h('div', { class: 'sheet-grab', 'aria-hidden': 'true' }),
    h('h2', { id: 'sheet-title' }), h('div', { class: 'sheet-body' }), h('div', { class: 'sheet-actions' }));
  // a click on the dialog box itself (not its content) is a click on the scrim
  dlg.addEventListener('click', e => { if (e.target === dlg) closeSheet(); });
  document.body.append(dlg);
  shell.sheet = dlg;
  return dlg;
}

// Opens the bottom sheet: title, body (strings or nodes), actions [{id, label, primary?}].  A visible Close button is
// added when no action closes it.  onAction(id) may return false (or a Promise of false) to keep the sheet open.
// Resolves the chosen action id, or null on Esc, scrim, Close or a second sheet.  Focus: the first field, then back.
// A replaced sheet is resolved null at once through shell.sheetDone; the close event of a dialog arrives from a queued
// task, so each open carries a token and its listener ignores an event of another open or one that arrives while the
// dialog is open again (R04-02).
function openSheet({ title, body = [], actions = [], onAction = null }) {
  if (shell.sheetDone) shell.sheetDone(null);
  closeSheet();
  const token = ++shell.sheetToken;
  const dlg = sheetEl();
  const opener = document.activeElement;
  $('#sheet-title', dlg).textContent = title;
  $('.sheet-body', dlg).replaceChildren(...body.map(b => (typeof b === 'string' ? h('p', { text: b }) : b)));
  const list = actions.length ? actions : [{ id: null, label: pageText('shellClose') }];
  let chosen = null;
  const buttons = list.map(a => h('button', {
    type: 'button', class: a.primary ? 'primary' : '', 'data-action': a.id === null ? '' : a.id,
    text: a.label, onclick: async () => {
      if (a.id !== null && onAction && (await onAction(a.id)) === false) return;
      chosen = a.id;
      dlg.close('');
    },
  }));
  $('.sheet-actions', dlg).replaceChildren(...buttons);
  return new Promise(resolve => {
    // the close event of this open: stale events (another open, dialog shown again) are ignored
    const onClose = () => {
      if (token === shell.sheetToken && !dlg.open) finish(chosen);
    };
    // settles this open once: focus back to the opener, listener removed, promise resolved
    const finish = value => {
      dlg.removeEventListener('close', onClose);
      if (shell.sheetDone === finish) shell.sheetDone = null;
      if (opener && opener.focus) opener.focus();
      resolve(value);
    };
    shell.sheetDone = finish;
    dlg.addEventListener('close', onClose);
    dlg.showModal();
    ($('input, select, textarea', dlg) || buttons[0]).focus();
  });
}

// ---------------------------------------------------------------- access and session lock

// Takes the access state ({passwordSet, loggedIn, setup}) and updates the header text and its one button.  `setup`
// (optional, 0.60.0): true while the first-run setup screen shows; html[data-shell-setup] then hides the navigation,
// the bottom bar and the access text and button (platform.css).  Omitted or false: the attribute goes.
function setAccess(state) {
  shell.access = { passwordSet: !!state.passwordSet, loggedIn: !!state.loggedIn, setup: !!state.setup };
  if (state.setup) document.documentElement.setAttribute('data-shell-setup', '');
  else document.documentElement.removeAttribute('data-shell-setup');
  const btn = $('#access-btn');
  if (!btn) return;
  $('#access-state').textContent = pageText(shell.access.loggedIn ? 'shellLoggedIn' : 'shellLoggedOut');
  btn.textContent = pageText(shell.access.loggedIn ? 'shellLogout' : 'shellLogin');
  document.documentElement.classList.toggle('logged-in', shell.access.loggedIn);
  refreshLockBar();
}

// ---------------------------------------------------------------- login bar (0.11.0, hook lockBar)

// True when element `el` is on show: no hidden ancestor and, in a browser, a box on the page (display none, e.g.
// .wide-only below 960 px, has none).
function shownEl(el) {
  if (el.closest('[hidden]')) return false;
  return typeof el.getClientRects !== 'function' || el.getClientRects().length > 0;
}

// True when section element `sec` holds a change control on show that the session lock stops: a control (or a
// locked control itself) inside SHELL_LOCKED and not inside SHELL_EXEMPT.
function lockedControlShown(sec) {
  for (const area of sec.querySelectorAll(SHELL_LOCKED)) {
    const list = area.matches(SHELL_CONTROLS) ? [area] : [...area.querySelectorAll(SHELL_CONTROLS)];
    if (list.some(c => !c.closest(SHELL_EXEMPT) && shownEl(c))) return true;
  }
  return false;
}

// The login bar #shell-lockbar at the end of main, made once (null without main): lock icon, bold title, muted text
// and the login button (openLogin()).
function lockBarEl() {
  if (shell.lockBar) return shell.lockBar;
  const main = $(`main#${SHELL_CONTENT_ID}`) || $('main');
  if (!main) return null;
  const btn = h('button', { type: 'button', class: 'lockbar-login', 'data-no-lock': '', text: pageText('shellLogin'),
    onclick: () => openLogin() });
  const bar = h('div', { id: 'shell-lockbar', class: 'lockbar', role: 'note', hidden: true }, icon('lock'),
    h('span', { class: 'lockbar-text' }, h('b', { class: 'lockbar-title' }), h('span', { class: 'lockbar-sub' })), btn);
  main.append(bar);
  shell.lockBar = bar;
  return bar;
}

// Shows or hides the login bar (only with the product's lockBar hook): shown while a password is set, there is no
// session, the section on show holds a locked control on show (lockedControlShown) and no save bar with pending
// changes is on show.  The texts come from the hook at each show.  Called on a route change, by setAccess(), by a
// save bar and by the product after it drew a section.
function refreshLockBar() {
  if (!shell.hooks.lockBar) return;
  const bar = lockBarEl();
  if (!bar) return;
  const sec = sectionEl(shell.current);
  const show = shell.access.passwordSet && !shell.access.loggedIn && !!sec && !sec.hidden &&
    lockedControlShown(sec) && ![...SHELL_DIRTY_BARS].some(shownEl);
  if (show) {
    const t = shell.hooks.lockBar() || {};
    $('.lockbar-title', bar).textContent = t.title || '';
    $('.lockbar-sub', bar).textContent = t.text || '';
    const btn = $('.lockbar-login', bar);
    btn.textContent = pageText('shellLogin');
    if (t.help) btn.setAttribute('data-help', t.help);
    else btn.removeAttribute('data-help');
  }
  bar.hidden = !show;
}

// Text of a failed login from the error `e` of the login request (ApiError of util.js): no connection, the lockout
// with the time left (429, Retry-After), a wrong password (401/403), else the server's message.  A product's login
// hook returns it (contract 12.3).
function loginError(e) {
  if (!e || e.status === 0) return pageText('shellLoginNoLink');
  if (e.status === 429) {
    return e.retryAfter > 0 ? pageText('shellLoginLocked', { time: fmtDuration(e.retryAfter) })
      : pageText('shellLoginLockedSoon');
  }
  if (e.status === 401 || e.status === 403) return pageText('shellLoginRefused');
  return e.message || pageText('shellLoginRefused');
}

// Runs the product's login hook for `password`: true after a login, else the error text for the sheet (the hook's
// own text, a wrong password for false, loginError() for a thrown error).
async function tryLogin(password) {
  const login = shell.hooks.login || (() => Promise.resolve(false));
  try {
    const result = await login(password);
    if (result === true) return true;
    return typeof result === 'string' && result ? result : pageText('shellLoginRefused');
  } catch (e) {
    return loginError(e);
  }
}

// Busy state of the login sheet while its request runs (0.11.0): the login button `btn` disabled with class busy (the
// spinner of platform.css), aria-busy and the text shellLoggingIn, the password field `input` read-only; `on` false
// puts both back.  `btn` may be null (no sheet).
function loginBusy(btn, input, on) {
  input.readOnly = on;
  if (!btn) return;
  btn.disabled = on;
  btn.classList.toggle('busy', on);
  btn.textContent = pageText(on ? 'shellLoggingIn' : 'shellLogin');
  if (on) btn.setAttribute('aria-busy', 'true');
  else btn.removeAttribute('aria-busy');
}

// The login sheet: the reason line (when given), a password field with its error inside the sheet; resolves true
// after a successful login.  An empty password is refused in the sheet without a request; while the request runs the
// login button is busy and the field read-only (loginBusy).
function loginSheet(reason) {
  const input = h('input', { type: 'password', id: 'sheet-password', autocomplete: 'current-password',
    'aria-describedby': 'sheet-password-err' });
  const err = h('p', { class: 'msg err', id: 'sheet-password-err', role: 'alert' });
  const field = h('div', { class: 'field' }, h('label', { for: 'sheet-password', text: pageText('shellPassword') }),
    input, err);
  const body = reason ? [h('p', { class: 'sheet-reason', text: reason }), field] : [field];
  let busy = false;
  // Enter (also the phone "Go" key) runs the login button once; ignored while a login request runs (R04-01)
  input.addEventListener('keydown', e => {
    if (e.key !== 'Enter') return;
    e.preventDefault();
    const btn = shell.sheet && $('button[data-action="login"]', shell.sheet);
    if (!busy && btn) btn.click();
  });
  return openSheet({
    title: pageText('shellLogin'), body,
    actions: [{ id: 'cancel', label: pageText('shellCancel') }, { id: 'login', label: pageText('shellLogin'),
      primary: true }],
    onAction: async id => {
      if (id !== 'login') return true;
      let result = pageText('shellLoginEmpty');
      if (input.value) {
        const btn = shell.sheet && $('button[data-action="login"]', shell.sheet);
        busy = true;
        loginBusy(btn, input, true);
        result = await tryLogin(input.value);
        busy = false;
        loginBusy(btn, input, false);
      }
      if (result === true) {
        setAccess({ passwordSet: true, loggedIn: true });
        return true;
      }
      err.textContent = result;
      input.value = '';
      input.focus();
      return false;
    },
  }).then(id => id === 'login');
}

// Opens the login sheet from code (a request answered 401, a locked control); one sheet for concurrent callers (the
// first caller's reason stays).  `reason`: one line saying why the login is needed (none from the header button).
// Resolves true after a successful login, false on cancel.
function openLogin(reason = '') {
  if (shell.login) return shell.login;
  if (shell.access.loggedIn) setAccess({ passwordSet: shell.access.passwordSet, loggedIn: false });
  shell.login = loginSheet(reason).finally(() => { shell.login = null; });
  return shell.login;
}

// The header button: log in through the sheet, or log out through the product's hook.
function accessButton() {
  if (shell.access.loggedIn) {
    if (shell.hooks.logout) shell.hooks.logout();
    return;
  }
  openLogin();
}

// The reason line of the login for locked control `el`: data-auth-reason of the control or of its locked area, else
// the default for a field (a settings change) or for any other control.
function lockReason(el) {
  const own = el.closest('[data-auth-reason]');
  if (own) return own.getAttribute('data-auth-reason');
  return pageText(isField(el) ? 'shellReasonField' : 'shellReasonAction');
}

// The locked control of event `e` without a session, or null: inside a locked area and not exempt (SHELL_EXEMPT).
function lockedTarget(e) {
  if (shell.access.loggedIn || !e.target || !e.target.closest) return null;
  if (!e.target.closest(SHELL_LOCKED) || e.target.closest(SHELL_EXEMPT)) return null;
  return e.target;
}

// True for a text-like field (focus and typing go to it), false for buttons, links, checkboxes and radios.
function isField(el) {
  return el.matches('select, textarea, input') && !el.matches('[type="checkbox"], [type="radio"], [type="button"], ' +
    '[type="submit"], [type="reset"], [type="file"]');
}

// Capture-phase click guard: a tap on a change control without a session is stopped, the login sheet opens and after
// a successful login the same control gets the tap once.  Everyday controls (.everyday) are never stopped.
function lockClick(e) {
  const target = lockedTarget(e);
  if (!target) return;
  e.preventDefault();
  e.stopImmediatePropagation();
  const control = target.closest('button, a, input, select, textarea, label') || target;
  openLogin(lockReason(control)).then(ok => {
    if (!ok) return;
    if (isField(control)) control.focus();
    else control.click();
  });
}

// Keys that read or move through a locked field without changing it; they pass without a session (R04-04).
var SHELL_READ_KEYS = new Set(['Tab', 'Escape', 'Shift', 'Control', 'Alt', 'Meta', 'ArrowLeft', 'ArrowRight',
  'ArrowUp', 'ArrowDown', 'Home', 'End', 'PageUp', 'PageDown']);

// Capture-phase key guard: a field of a locked area without a session takes the focus (the keyboard can read and move
// through the form) but no changing key; such a key opens the login sheet with the field as its opener, so a cancel
// gives the focus back to it, and after a successful login the field has the focus (R04-04).
function lockField(e) {
  const target = lockedTarget(e);
  if (!target || !isField(target) || SHELL_READ_KEYS.has(e.key)) return;
  e.preventDefault();
  e.stopImmediatePropagation();
  if (target.focus && document.activeElement !== target) target.focus();
  openLogin(lockReason(target)).then(ok => { if (ok) target.focus(); });
}

// ---------------------------------------------------------------- advanced view (0.22.0, hook advancedMode)

// The advanced view at the start: the stored choice, else the hook's `defaultOn` (off without it); on without the
// hook.
function storedAdvanced() {
  if (!shell.hooks.advancedMode) return true;
  let kept = null;
  try {
    kept = localStorage.getItem(SHELL_ADVANCED_KEY);
  } catch { /* storage blocked: the default */ }
  if (kept === '1' || kept === '0') return kept === '1';
  return (shell.hooks.advancedMode() || {}).defaultOn === true;
}

// Switches the advanced view (only with the advancedMode hook): keeps the choice in localStorage, puts class
// `advanced` on <html> (platform.css hides [data-advanced] without it), sets every switch, re-checks the login bar
// and re-reads the sections, so an `advanced` section on show is left.  Promise<bool> of refreshSections().
function setAdvanced(on) {
  const next = !!on;
  if (!shell.hooks.advancedMode || next === shell.advanced) return Promise.resolve(true);
  shell.advanced = next;
  try {
    localStorage.setItem(SHELL_ADVANCED_KEY, next ? '1' : '0');
  } catch { /* storage blocked: the choice lasts until the page reloads */ }
  document.documentElement.classList.toggle('advanced', next);
  for (const box of $$('.nav-advanced input')) box.checked = next;
  refreshLockBar();
  return refreshSections();
}

// The advanced view switch with input id `id` (.nav-advanced): the label `shellAdvanced`, the product's "?" element
// (helpButton of the hook) and a switch carrying the hook's help key; it changes no setting, so the session lock
// lets it through.  A change in the side navigation redraws it, so the focus goes back to the new switch.
function advancedSwitch(id) {
  const opt = shell.hooks.advancedMode() || {};
  const box = h('input', { type: 'checkbox', role: 'switch', id, 'data-no-lock': '', 'data-help': opt.help || null });
  box.checked = shell.advanced;
  box.addEventListener('change', () => {
    setAdvanced(box.checked);
    const now = $(`#${id}`);
    if (now && now !== box) now.focus();
  });
  return h('div', { class: 'nav-advanced' }, h('label', { for: id, text: pageText('shellAdvanced') }),
    opt.helpButton || null, box);
}

// ---------------------------------------------------------------- theme

// Applies theme mode `mode` and keeps it in localStorage ("dark", the default, as none).
function storeTheme(mode) {
  applyTheme(mode);
  try {
    if (mode === 'dark') localStorage.removeItem('theme');
    else localStorage.setItem('theme', mode);
  } catch { /* storage blocked: the choice lasts until the page reloads */ }
}

// The theme button without the themeSheet hook: dark → light → auto → dark; from graphite, ink or crystal (a choice
// kept from a sheet) it goes to light.
function nextTheme() {
  const order = ['dark', 'light', 'auto'];
  const at = order.indexOf(currentTheme());
  storeTheme(at < 0 ? 'light' : order[(at + 1) % order.length]);
}

// The theme sheet (0.36.0, hook themeSheet): a fieldset of one radio per mode of THEMES with its name and one-line
// description; the legend names the mode in effect and carries the hook's help.  A change applies and stores at once;
// Close or Esc closes.  Promise of openSheet.
function openThemeSheet() {
  const opt = shell.hooks.themeSheet() || {};
  const now = h('span', { text: pageText('themeLabel', { name: THEME_NAMES[currentTheme()] }) });
  const desc = { auto: 'themeDescAuto', light: 'themeDescLight', dark: 'themeDescDark', graphite: 'themeDescGraphite',
    ink: 'themeDescInk', crystal: 'themeDescCrystal' };
  const rows = THEMES.map(mode => {
    const box = h('input', { type: 'radio', name: 'theme-mode', value: mode, id: `theme-${mode}`,
      'data-no-lock': '' });
    box.checked = mode === currentTheme();
    box.addEventListener('change', () => {
      if (!box.checked) return;
      storeTheme(mode);
      now.textContent = pageText('themeLabel', { name: THEME_NAMES[mode] });
    });
    return h('label', { class: 'theme-choice', for: `theme-${mode}` }, box,
      h('span', { class: 'theme-name', text: THEME_NAMES[mode] }), h('span', { class: 'theme-desc', text:
        pageText(desc[mode]) }));
  });
  const set = h('fieldset', { class: 'theme-modes' },
    h('legend', { 'data-help': opt.help || null }, now, opt.helpButton || null), ...rows);
  return openSheet({ title: pageText('themeSheetTitle'), body: [set] });
}

// ---------------------------------------------------------------- components

// Search field (.search): a labelled type=search input with a clear button; onInput(text) runs on every change.
function searchField(id, onInput) {
  const input = h('input', { type: 'search', id, name: id, autocomplete: 'off', enterkeyhint: 'search' });
  const clear = h('button', { type: 'button', class: 'quiet search-clear', text: pageText('shellClear') });
  const run = () => {
    clear.hidden = !input.value;
    onInput(input.value);
  };
  input.addEventListener('input', run);
  clear.addEventListener('click', () => {
    input.value = '';
    run();
    input.focus();
  });
  clear.hidden = true;
  const label = h('label', { for: id }, icon('search'), h('span', { text: pageText('shellSearch') }));
  return h('div', { class: 'search' }, label, input, clear);
}

// Save bars with pending changes (sticky on the phone); the toasts sit above them below 960 px (R04-39).
var SHELL_DIRTY_BARS = new Set();

// Records whether save bar `el` shows pending changes and puts the page state on <html>: class savebar-shown and
// the CSS variable --savebar-h (height of the tallest such bar) that platform.css uses to lift the toasts.
function markSaveBar(el, dirty) {
  if (dirty) SHELL_DIRTY_BARS.add(el);
  else SHELL_DIRTY_BARS.delete(el);
  const root = document.documentElement;
  root.classList.toggle('savebar-shown', SHELL_DIRTY_BARS.size > 0);
  const tallest = Math.max(0, ...[...SHELL_DIRTY_BARS].map(b => b.offsetHeight || 0));
  if (root.style && root.style.setProperty) root.style.setProperty('--savebar-h', `${tallest}px`);
  refreshLockBar();
}

// Save bar (.savebar) of a multi-field form: hidden until setDirty(true).  Save runs onSave() → Promise<bool> and
// shows "Zapisano" on success; Cancel runs onCancel() and is left out without onCancel.  `form` (id of a <form>):
// Save is that form's submit button (Enter in a field saves, the browser checks the fields first) and onSave runs on
// its submit.  setDirty(on, {changed, restart}) shows the labels of the changed fields and the restart note; with
// `restart` Save reads "Zapisz i uruchom ponownie".  `help`: an element (e.g. a "?" button with data-no-lock) in the
// text row.  `status: true` adds a status line kept while nothing is pending (setStatus(text, kind), kind ''|'ok'|
// 'warn'|'err'): the bar then stays visible at the end of its section; `stickyWhenDirty` makes it sticky only while
// changes are pending.  Returns { el, setDirty, setStatus }.
function saveBar({ onSave, onCancel, form = '', help = null, status = false, stickyWhenDirty = false }) {
  const save = h('button', { type: form ? 'submit' : 'button', class: 'primary', text: pageText('shellSave') });
  if (form) save.setAttribute('form', form);
  const cancel = onCancel ? h('button', { type: 'button', text: pageText('shellCancel') }) : null;
  const head = h('span', { class: 'savebar-head', text: pageText('shellUnsaved') });
  const list = h('span', { class: 'savebar-detail', hidden: true });
  const note = h('span', { class: 'savebar-detail', hidden: true, text: pageText('shellRestartNote') });
  const line = h('span', { class: 'savebar-status', hidden: true });
  const text = h('span', { class: 'savebar-text' }, head, list, note, line);
  if (help) {
    text.classList.add('has-help');
    text.append(help);
  }
  const cls = 'savebar' + (status ? ' has-status' : '') + (stickyWhenDirty ? ' sticky-dirty' : '');
  const el = h('div', { class: cls, 'aria-live': 'polite', hidden: !status }, text);
  if (cancel) el.append(cancel);
  el.append(save);
  let dirty = false;
  // Shows the pending or the resting state; the status line only while nothing is pending.
  const setDirty = (on, { changed = [], restart = false } = {}) => {
    dirty = Boolean(on);
    el.hidden = !dirty && !status;
    el.classList.toggle('dirty', dirty);
    head.hidden = !dirty;
    save.hidden = !dirty;
    if (cancel) cancel.hidden = !dirty;
    save.textContent = pageText(dirty && restart ? 'shellSaveRestart' : 'shellSave');
    list.textContent = changed.length ? pageText('shellChanged', { list: changed.join(', ') }) : '';
    list.hidden = !dirty || !changed.length;
    note.hidden = !dirty || !restart;
    line.hidden = dirty || !line.textContent;
    markSaveBar(el, dirty);
  };
  // Sets the status line (save result, error, hint); empty text hides it.  No effect without `status`.
  const setStatus = (msg = '', kind = '') => {
    if (!status) return;
    line.textContent = msg;
    line.className = 'savebar-status' + (kind ? ' ' + kind : '');
    line.hidden = dirty || !msg;
  };
  if (cancel) {
    cancel.addEventListener('click', () => {
      setDirty(false);
      onCancel();
    });
  }
  const run = async () => {
    save.disabled = true;
    try {
      if (await onSave()) {
        setDirty(false);
        toast(pageText('shellSaved'));
      }
    } finally {
      save.disabled = false;
    }
  };
  const target = form ? document.getElementById(form) : null;
  if (target) {
    target.addEventListener('submit', e => {
      e.preventDefault();
      if (!save.disabled) run();
    });
  } else {
    save.addEventListener('click', run);
  }
  setDirty(false);
  return { el, setDirty, setStatus };
}

// Keeps --shell-head-h on the root at the real height of the header (two rows below 560 px with .head-extra), for
// the product's sticky elements (contract 12.6); runs at the start and on every resize.
function trackHeadHeight() {
  const head = $('#shell-head');
  if (!head || !head.getBoundingClientRect) return;
  const set = () => {
    const px = Math.ceil(head.getBoundingClientRect().height);
    if (px > 0) document.documentElement.style.setProperty('--shell-head-h', `${px}px`);
  };
  set();
  window.addEventListener('resize', set);
  if (typeof ResizeObserver === 'function') new ResizeObserver(set).observe(head);
}

// ---------------------------------------------------------------- start

// Builds the header controls, both navigations and the routing once the page is parsed (called by defineSections).
function startShell() {
  const head = $('#shell-head');
  if (head && !$('#shell-title')) {
    // with the themeSheet hook (0.36.0) the button is an icon that opens the sheet; without it a labelled cycle
    const sheet = !!shell.hooks.themeSheet;
    const theme = h('button', { type: 'button', id: 'theme', class: 'quiet', 'data-fixed-icon': '',
      onclick: sheet ? openThemeSheet : nextTheme }, icon('sun-moon'), sheet ? null : h('span', { class: 'lbl' }));
    head.append(h('h1', { id: 'shell-title' }), h('span', { id: 'access-state', class: 'access' }),
      h('button', { type: 'button', id: 'access-btn', onclick: accessButton }), theme);
  }
  if (!$('#shell-nav')) document.body.append(h('nav', { id: 'shell-nav', 'aria-label': pageText('shellNav') }));
  if (!$('#shell-bar')) document.body.append(h('nav', { id: 'shell-bar', 'aria-label': pageText('shellNav') }));
  shell.advanced = storedAdvanced();
  document.documentElement.classList.toggle('advanced', shell.advanced);
  setAccess(shell.access);
  trackHeadHeight();
  // the header title follows the view when the window crosses 960 px (labelWide)
  if (typeof matchMedia === 'function') {
    const mq = matchMedia(SHELL_WIDE);
    if (mq && mq.addEventListener) mq.addEventListener('change', setTitle);
  }
  if ($('#theme') && $('meta[name="theme-color"]')) applyTheme(currentTheme());
  renderNav();
  window.addEventListener('hashchange', route);
  return route();
}

document.addEventListener('click', lockClick, true);
document.addEventListener('keydown', lockField, true);
