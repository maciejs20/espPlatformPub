// Log view of the "Serwis" tab: polls GET /api/logs (docs/api.md "Dziennik") while the tab is shown,
// keeps up to LOG_MAX_ENTRIES entries, filters them by level and text, follows the end of the list
// and saves the entries as a text file.  Each entry shows its local date and time when the device clock is set
// (the reply's epoch / uptime_ms pair, espPlatform 0.12.0), else seconds since start with a note above the list.
// ---------------------------------------------------------------- log

var logNext = 0;        // "since" of the next request (the first entry not read yet)
var logEntries = [];    // entries read so far, oldest first
var logTimer = null;
var logPaused = false;  // "Wstrzymaj": no polling, the view stays as it is
var LEVEL_CH = ['N', 'E', 'W', 'I', 'D', 'V'];
var logClock = null;    // {epoch, up} of the last reply with a set device clock; null while it is not set

// True when entry `e` passes the level and text filter (a gap note always shows).
function logVisible(e) {
  const max = Number($('#log-level').value);
  const q = $('#log-find').value.trim().toLowerCase();
  return (e.gap || e.lvl <= max) && (!q || e.msg.toLowerCase().includes(q));
}

// Clock pair of log reply `r`: {epoch, up} when the device clock is set (epoch > 0), else null.
function logClockOf(r) {
  return r && r.epoch > 0 && Number.isFinite(r.uptime_ms) ? { epoch: r.epoch, up: r.uptime_ms } : null;
}

// Unix time in ms of an entry stamped `ms` (device millis()) under clock pair `c`: epoch * 1000 plus the signed
// 32-bit distance from the pair's uptime, so the millis() wrap after 49.7 days keeps the order.
function logWallMs(ms, c) {
  return c.epoch * 1000 + ((ms - c.up) | 0);
}

// Local date and time "YYYY-MM-DD HH:MM:SS" (24 h, the browser's time zone) of Unix time `wall` in ms.
function logDate(wall) {
  const d = new Date(wall);
  const p = n => String(n).padStart(2, '0');
  return `${d.getFullYear()}-${p(d.getMonth() + 1)}-${p(d.getDate())} ${p(d.getHours())}:${p(d.getMinutes())}:` +
    p(d.getSeconds());
}

// Time of an entry: its local date and time while the device clock is set, else seconds since start with a
// decimal comma and no grouping, like the rest of the page ("288,838"); the saved text file keeps the dot of
// the serial log.
function logTime(ms) {
  if (logClock) return logDate(logWallMs(ms, logClock));
  return (ms / 1000).toLocaleString(PAGE_TEXTS.locale,
    { minimumFractionDigits: 3, maximumFractionDigits: 3, useGrouping: false });
}

// Note above the list while the device clock is not set (the times are seconds since start); made once before
// #log, so the product's page needs no element of its own.  The view's class `dated` widens the time column.
function logClockNote() {
  const box = $('#log');
  let note = $('#log-clock');
  if (!note && !logClock) {
    note = h('p', { id: 'log-clock', class: 'log-clock', text: pageText('logUptimeNote') });
    box.before(note);
  }
  if (note) note.hidden = !!logClock;
  box.classList.toggle('dated', !!logClock);
}

// Takes the clock pair of reply `r`; redraws every row when the device clock became set or unset.
function takeLogClock(r) {
  const c = logClockOf(r);
  const changed = !c !== !logClock;
  logClock = c;
  logClockNote();
  if (changed && logEntries.length) renderLog(logEntries, true);
}

// One row of the view: date and time (or seconds since start), level letter, message; a gap note in italics.
function logRow(e) {
  return h('div', { class: e.gap ? 'gap' : 'l' + e.lvl },
    h('time', { text: e.gap ? '' : logTime(e.t) }),
    h('span', { class: 'lv', text: e.gap ? '…' : (LEVEL_CH[e.lvl] || '?') }),
    h('span', { class: 'm', text: e.msg }));
}

// Adds the visible `entries` to the view (`reset` = draw from scratch) and keeps the view at its end
// when it was there (scrollLogToEnd).
function renderLog(entries, reset) {
  const box = $('#log');
  const atBottom = box.scrollTop + box.clientHeight >= box.scrollHeight - 8;
  if (reset) box.replaceChildren();
  $('.log-empty', box)?.remove();
  box.append(...entries.filter(logVisible).map(logRow));
  while (box.childElementCount > LOG_MAX_ENTRIES) box.firstElementChild.remove();
  if (!box.childElementCount) {
    box.append(h('p', { class: 'log-empty',
      text: pageText(logEntries.length ? 'logNoMatch' : 'logEmpty') }));
  }
  if (atBottom || reset) scrollLogToEnd(box, 4);
}

// Scrolls the view to its end and, while lazily drawn rows still change the height (a wrapped row is
// taller than its placeholder), again after the next layout, at most `tries` more times.
function scrollLogToEnd(box, tries) {
  box.scrollTop = box.scrollHeight;
  if (tries <= 0) return;
  // Two frames: the first runs before the layout of the newly visible rows, the second after it.
  requestAnimationFrame(() => requestAnimationFrame(() => {
    if (box.scrollTop + box.clientHeight < box.scrollHeight - 1) scrollLogToEnd(box, tries - 1);
  }));
}

// Stores new entries (at most LOG_MAX_ENTRIES, the oldest go first) and adds them to the view.
function addLog(entries) {
  logEntries.push(...entries);
  if (logEntries.length > LOG_MAX_ENTRIES) logEntries.splice(0, logEntries.length - LOG_MAX_ENTRIES);
  renderLog(entries, false);
}

// Reads the entries after logNext and plans the next read: at once when the answer was a full page
// (more entries wait on the panel), else after LOG_PERIOD_MS.  Only while "Serwis" is shown, the
// browser tab is visible and the view is not paused.
async function pollLogs() {
  clearTimeout(logTimer);
  logTimer = null;
  if (activeTab !== 'system' || logPaused || document.hidden) return;
  // While an upload or a restart holds the status reads (holdPolling, docs/contract.md 4.3) the device is busy or
  // away: no read, so no "most nie odpowiada" for what the page already shows; the next try waits its period.
  if (holdPolling) {
    logTimer = setTimeout(pollLogs, LOG_PERIOD_MS);
    return;
  }
  let full = false;
  try {
    const r = await api('/api/logs?since=' + logNext);
    const add = [];
    if (r.dropped) {
      add.push({ gap: true,
        msg: pageText('logDropped',
          { count: r.dropped, entries: pagePlural('logEntryForms', r.dropped) }) });
    }
    add.push(...(r.entries || []));
    takeLogClock(r);
    if (add.length) addLog(add);
    else if (!$('#log').childElementCount) renderLog([], true);
    logNext = r.next;
    full = (r.entries || []).length >= LOG_API_PAGE;
    setMsg($('#log-msg'), '');
  } catch (e) {
    // The network comes back on a later try; until then the failure stays visible above the list.  A read that
    // fails after an upload or a restart began says nothing: that wait has its own message.
    if (!holdPolling) {
      setMsg($('#log-msg'),
        pageText('logReadFailed',
          { reason: e.message, sec: LOG_PERIOD_MS / 1000 }), 'err');
    }
  }
  if (activeTab === 'system' && !logPaused && !document.hidden) logTimer = setTimeout(pollLogs, full ? 0
      : LOG_PERIOD_MS);
}

// Time column of a saved line: local date and time with milliseconds while the device clock is set, else seconds
// since start with the dot of the serial log.
function logFileTime(ms) {
  if (!logClock) return (ms / 1000).toFixed(3).padStart(10);
  const wall = logWallMs(ms, logClock);
  return `${logDate(wall)}.${String(((wall % 1000) + 1000) % 1000).padStart(3, '0')}`;
}

// "Pobierz": saves every stored entry (not only the filtered ones) as <host>-dziennik-<date>.txt.
function saveLog() {
  const text = logEntries.map(e => (e.gap ? `… ${e.msg}`
    : `${logFileTime(e.t)} ${LEVEL_CH[e.lvl] || '?'} ${e.msg}`)).join('\r\n');
  const host = (lastStatus && lastStatus.device && lastStatus.device.hostname) || pageText('logFileHost');
  const stamp = new Date().toISOString().slice(0, 19).replace(/[:T]/g, '-');
  const a = h('a', { href: URL.createObjectURL(new Blob([text + '\r\n'], { type: 'text/plain' })),
    download: `${host}-${pageText('logFileWord')}-${stamp}.txt` });
  document.body.append(a);
  a.click();
  setTimeout(() => { URL.revokeObjectURL(a.href); a.remove(); }, 1000);
}
