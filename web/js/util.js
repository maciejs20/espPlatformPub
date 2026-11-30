// Shared helpers of the web page: DOM elements, HTTP requests to the panel API (docs/api.md), number
// and text formatting, toasts and the confirmation dialog, the theme.  No external dependencies and no knowledge of the
// product: its pages, names and texts are in its own page script (web/js/panel_page.js on this product).  Requests
// that change state carry the login that the page's login flow supplies through setRequestAuth(); this file does not
// know how it is kept or checked.  The panel server has few sockets, so the page sends at most one request at a time
// (queue).
'use strict';

var STATUS_PERIOD_MS = 5000;
var STATUS_BACKOFF_MAX_MS = 10000; // F26: a panel that is back shows up within 10 s
var CPU_RETRY_MS = 2500; // cfg::kCpuLoadPeriodMs (2 s) plus a margin: the next request sees the first window
var LOG_PERIOD_MS = 2000;
var REQUEST_TIMEOUT_MS = 10000;
var LOG_MAX_ENTRIES = 1000; // cfg::kLogSlots: entries the panel keeps (1000 since 0.1.265)
var LOG_API_PAGE = 100; // cfg::kLogApiMaxEntries – pełna odpowiedź = na urządzeniu czeka więcej
var SCAN_POLL_MS = 1500;
var SCAN_POLL_LIMIT = 20; // ok. 30 s – skan trwa zwykle 2–3 s
var RESTART_WAIT_MS = 120000;
var RESTART_PROBE_MS = 2000;
var OTA_TIMEOUT_MS = 180000;

// ---------------------------------------------------------------- page texts

// Texts of the shared page scripts in the page language (docs/contract.md 4.4, W-19, op. 2026-11-06): the defaults
// are the Polish texts; a product's page script replaces any of them with setPageTexts() while the scripts load.
// `locale` formats numbers and times; {name} places are filled by pageText(); a *Forms entry holds the three plural
// forms of plural() (one, few, many; a language without "few" repeats "many").  API error texts are not here: they
// come from the firmware.
var PAGE_TEXTS = {
  locale: 'pl-PL',
  askClose: 'Zamknij',
  askConfirm: 'Potwierdź',
  assetsBroken: 'Połączenie przerwane podczas wysyłania. Wgraj plik ponownie.',
  assetsChecking: 'Urządzenie zapisuje i sprawdza grafikę…',
  assetsDone: 'Wgrano i sprawdzono (wersja {version}, suma {checksum}). Urządzenie używa nowej grafiki.',
  assetsDoneNoSum: 'Wgrano i sprawdzono (wersja {version}). Urządzenie używa nowej grafiki.',
  assetsDropSub: 'Czcionki i grafika interfejsu – bez restartu',
  assetsNowIncomplete: 'Na urządzeniu: wersja formatu {version}, suma kontrolna {checksum} (czcionki z innej kompilacji).',
  assetsNowIncompleteNoSum: 'Na urządzeniu: wersja formatu {version} (czcionki z innej kompilacji).',
  assetsNowMissing: 'Na urządzeniu: brak poprawnego obrazu – wgraj assets.bin z tej samej kompilacji co firmware.',
  assetsNowOk: 'Na urządzeniu: wersja formatu {version}, suma kontrolna {checksum}.',
  assetsNowOkNoSum: 'Na urządzeniu: wersja formatu {version}.',
  assetsNowUpdating: 'Na urządzeniu: trwa wgrywanie.',
  assetsTimeout: 'Przekroczony czas wysyłania. Wgraj plik ponownie.',
  assetsTooSmall: 'Ten plik jest za mały, to nie jest assets.bin.',
  downloadFailed: 'Nie pobrano: {reason}',
  dropAfter: ' albo wybierz plik',
  dropBefore: 'Upuść tu ',
  logDropped: 'pominięto {count} {entries} (wypadły z bufora urządzenia)',
  logEmpty: 'Brak wpisów.',
  logFileHost: 'panel',
  logFileWord: 'dziennik',
  logNoMatch: 'Brak wpisów pasujących do filtra.',
  logReadFailed: 'Nie udało się odczytać dziennika: {reason}. Kolejna próba za {sec} s.',
  logUptimeNote: 'Zegar urządzenia nie jest ustawiony: czas wpisów to czas od startu w sekundach.',
  memAbsent: 'Brak tej pamięci w urządzeniu.',
  memAssetsOut: 'Czcionki i skórki poza stałymi',
  memAssetsSaved: '{moved}: {before} → {after} stron, −{saved} PSRAM',
  memAssetsUnused: 'brak (partycja assets nieużywana)',
  memBarLabel: 'Zgłoszone bloki {listed}, pozostałe {other}, wolne {free} z {total}',
  memBlocksCaption: 'Bloki: {title}',
  memBoot: 'Pamięć zajęta przy starcie',
  memBootDropped: 'Kroki poza tabelą: {count}.',
  memBootHint:
    'RAM wewnętrzny zajęty przez każdy krok startu (różnica wolnej pamięci przed i po kroku; zadania ' +
    'startujące równocześnie mogą dodać swoje bloki).',
  memChunkFailed: ' – błąd przydziału',
  memChunkLimit: ' – limit, mało wolnego',
  memColBlock: 'Blok',
  memColFreeAfter: 'Wolne po kroku',
  memColLargest: 'Największy blok',
  memColMinFree: 'Najmniej wolnego',
  memColPartition: 'Partycja',
  memColSize: 'Rozmiar',
  memColStep: 'Krok',
  memColTask: 'Zadanie',
  memColUsed: 'Zajęte',
  memKeyFree: 'Wolne ',
  memKeyListed: 'Zgłoszone ',
  memKeyOther: 'Pozostałe ',
  memLargest: 'Największy wolny blok',
  memLvglChunks: 'Pula LVGL dodane części',
  memLvglFrag: 'Pula LVGL fragmentacja',
  memLvglPeak: 'Pula LVGL szczyt',
  memLvglUsed: 'Pula LVGL zajęta',
  memMax: 'maks. {count}',
  memMinFree: 'Najmniej wolnego od startu',
  memNo: 'nie',
  memNoData: 'brak danych',
  memNotApplicable: 'nie dotyczy',
  memNvsNamespaces: 'NVS: przestrzenie nazw',
  memNvsUsed: 'NVS: zajęte wpisy',
  memOf: '{used} z {total}',
  memOnChip: ' w układzie',
  memPartAge: ' (stan sprzed {sec} s)',
  memPartAssets: 'czcionki i skórki {size}',
  memPartEmpty: 'pusta',
  memPartImage: 'obraz {size}',
  memPartRunning: 'uruchomiona',
  memPartsCaption: 'Tablica partycji',
  memPeakLimit: 'szczyt {peak} · limit {limit}',
  memReadFailed: 'Nie udało się odczytać pamięci: {reason}. Kolejna próba za {sec} s.',
  memRegistryOff: 'Rejestr bloków jest niedostępny – lista bloków może być pusta.',
  memRest: 'Pozostałe (nieprzypisane)',
  memSmall: 'Pozostałe zgłoszone (mniejsze)',
  memRestMeta: 'sterta systemu, stos sieciowy, małe i krótkie bloki',
  memRodata: 'Stałe (.flash.rodata)',
  memRodataXip: 'Stałe w PSRAM (XIP)',
  memSram: 'RAM wewnętrzny (SRAM)',
  memStackLow: ' – poniżej progu',
  memStacks: 'Stosy zadań',
  memStacksNone: 'Urządzenie nie podało stosów zadań.',
  memTaskStopped: 'zadanie nie działa',
  memText: 'Kod programu (.flash.text)',
  memTextXip: 'Kod w PSRAM (XIP)',
  memUsedOf: ' zajęte z {total}',
  memXipCopy: 'Kopia kodu i stałych (XIP, poza stertą)',
  memXipHint:
    'Przy XIP z PSRAM kod i stałe są przy starcie kopiowane do PSRAM całymi stronami po 64 KB – ta ' +
    'część PSRAM nie należy do sterty i nie ma jej w karcie PSRAM wyżej.',
  netHttpStatus: 'urządzenie zgłosiło błąd (HTTP {status})',
  netNoAnswer: 'urządzenie nie odpowiada',
  netNoLink: 'brak połączenia z urządzeniem',
  otaBack: 'Urządzenie działa (wersja {version}). Odświeżam stronę…',
  otaBroken: 'Połączenie przerwane podczas wysyłania.',
  otaChecking: 'Urządzenie sprawdza i zapisuje obraz…',
  otaDone: 'Wgrano i sprawdzono. Urządzenie uruchamia się ponownie…',
  otaDropSub: 'Plik firmware (.bin) tego urządzenia',
  otaForceBody1:
    'Urządzenie nie znalazło w pliku znacznika firmware tego projektu – plik może pochodzić z innego ' +
    'urządzenia.',
  otaForceBody2:
    'Pozostałe kontrole (układ ESP32-S3, suma kontrolna) obowiązują. Jeśli nowy firmware nie ' +
    'wystartuje poprawnie, urządzenie samo wróci do obecnej wersji.',
  otaForceHint: '. Jeśli to na pewno obraz dla tego urządzenia, użyj „Wgraj mimo to”.',
  otaForceOk: 'Wgraj mimo to',
  otaForceTitle: 'Wgrać obraz bez znacznika tego urządzenia?',
  otaNotBack:
    'Urządzenie nie wróciło w ciągu 2 minut. Sprawdź je na miejscu – po awarii samo wraca do poprzedniej wersji.',
  otaTimeout: 'Przekroczony czas wysyłania.',
  otaTooSmall: 'Ten plik jest za mały, to nie jest firmware.',
  otaWaiting: 'Wgrano. Czekam na ponowny start urządzenia…',
  shellAdvanced: 'Tryb zaawansowany',
  shellBadgeFlag: 'wymaga uwagi',
  shellCancel: 'Anuluj',
  shellChanged: 'Zmienione: {list}',
  shellClear: 'Wyczyść',
  shellClose: 'Zamknij',
  shellLoggedIn: 'Administrator',
  shellLoggedOut: 'Tylko podgląd',
  shellLoggingIn: 'Logowanie…',
  shellLogin: 'Zaloguj się',
  shellLoginEmpty: 'Wpisz hasło.',
  shellLoginLocked: 'Za dużo nieudanych prób. Spróbuj ponownie za {time}.',
  shellLoginLockedSoon: 'Za dużo nieudanych prób. Spróbuj ponownie za kilka minut.',
  shellLoginNoLink: 'Brak połączenia z urządzeniem. Sprawdź sieć i spróbuj ponownie.',
  shellLoginRefused: 'Nieprawidłowe hasło. Sprawdź je i spróbuj ponownie.',
  shellLogout: 'Wyloguj',
  shellMore: 'Więcej',
  shellMoreBadge: 'nowe',
  shellNavRest: 'Ustawienia i diagnostyka',
  shellNav: 'Sekcje',
  shellPassword: 'Hasło',
  shellReasonAction: 'Ta zmiana wymaga logowania.',
  shellReasonField: 'Zmiana ustawień wymaga logowania.',
  shellReasonRequest: 'Zapis zmian wymaga logowania.',
  shellRestartNote: 'Zmiana zadziała po ponownym uruchomieniu.',
  shellSave: 'Zapisz',
  shellSaveRestart: 'Zapisz i uruchom ponownie',
  shellSaved: 'Zapisano',
  shellSearch: 'Szukaj',
  shellUnsaved: 'Niezapisane zmiany',
  themeLabel: 'Motyw: {name}',
  themeSheetTitle: 'Motyw',
  themeDescAuto: 'Jasny lub ciemny, jak w systemie',
  themeDescLight: 'Jasne tło',
  themeDescDark: 'Ciemne tło, niebieski akcent',
  themeDescGraphite: 'Ciemny i ciepły, kolor tylko dla stanów',
  themeDescInk: 'Jasny papier i linie tuszu',
  themeDescCrystal: 'Jasne, przejrzyste listy i zaokrąglone kontrolki',
  uploadPercent: 'Wysyłanie {pct}%',
  uploadRejected: 'Odrzucone: {text}{hint}',
  uploadStart: 'Wysyłanie…',
  logEntryForms: ['wpis', 'wpisy', 'wpisów'],
  memBlockForms: ['blok', 'bloki', 'bloków'],
  memPageForms: ['strona', 'strony', 'stron'],
};

// Takes the product's texts: a known key with a value of the default's type (a string, or for *Forms three strings)
// replaces the default; `netModes`, `resetNames` (by firmware name), `themeNames` (objects, per key) and
// `signalWords` (five strings) replace NET_MODES, RESET_NAMES, THEME_NAMES and SIGNAL_WORDS.  Anything else is
// ignored, so a text left out keeps the Polish default.
function setPageTexts(texts) {
  const given = texts || {};
  for (const [key, value] of Object.entries(given)) {
    const old = PAGE_TEXTS[key];
    if (typeof old === 'string' && typeof value === 'string') PAGE_TEXTS[key] = value;
    else if (Array.isArray(old) && Array.isArray(value) && value.length === old.length) PAGE_TEXTS[key] = value.slice();
  }
  if (given.netModes) NET_MODES = Object.assign({}, NET_MODES, given.netModes);
  if (given.themeNames) THEME_NAMES = Object.assign({}, THEME_NAMES, given.themeNames);
  if (given.resetNames) RESET_NAMES = RESET_NAMES.map(([k, v]) => [k, given.resetNames[k] || v]);
  if (Array.isArray(given.signalWords) && given.signalWords.length === SIGNAL_WORDS.length) {
    SIGNAL_WORDS = given.signalWords.slice();
  }
}

// The page text `key` with its {name} places filled from `params` (a missing value leaves the place empty); the key
// itself when there is no such text, so a typo shows on the page.
function pageText(key, params = {}) {
  const text = typeof PAGE_TEXTS[key] === 'string' ? PAGE_TEXTS[key] : key;
  return text.replace(/{([a-zA-Z0-9_]+)}/g, (_, name) => (
    params[name] === undefined || params[name] === null ? '' : String(params[name])));
}

// The plural form of `n` from the three forms of page text `key` (see PAGE_TEXTS).
function pagePlural(key, n) {
  const forms = PAGE_TEXTS[key];
  return plural(n, forms[0], forms[1], forms[2]);
}

// First element matching `sel` under `root`, or null.
var $ = (sel, root = document) => root.querySelector(sel);
// Every element matching `sel` under `root`, as an array.
var $$ = (sel, root = document) => Array.from(root.querySelectorAll(sel));

// Appends to `out` the item of every rule of `rules` (in table order) whose `on(...args)` is true: the table-driven
// irregularity lists of the dashboard (Z-579).  A rule is { on: (...args) => bool, item: (...args) => entry }.
function addRules(out, rules, ...args) {
  for (const rule of rules) {
    if (rule.on(...args)) out.push(rule.item(...args));
  }
  return out;
}

// Element DOM z atrybutami i dziećmi; tekst zawsze przez textContent (dane z panelu to nie HTML).
function h(tag, attrs = {}, ...children) {
  const el = document.createElement(tag);
  for (const [k, v] of Object.entries(attrs)) {
    if (v === undefined || v === null || v === false) continue;
    if (k === 'class') el.className = v;
    else if (k === 'text') el.textContent = v;
    else if (k.startsWith('on')) el.addEventListener(k.slice(2), v);
    else el.setAttribute(k, v === true ? '' : v);
  }
  for (const c of children.flat()) {
    if (c !== undefined && c !== null && c !== false) el.append(c);
  }
  return el;
}

// ---------------------------------------------------------------- HTTP

// Error of an API request: HTTP status (0 = no answer), Polish message, the field it is about and the seconds to wait
// before a new try (Retry-After of a 429 lockout, 0 when not given).
class ApiError extends Error {
  // Keeps the status, the field and the wait next to the message.
  constructor(status, message, field, retryAfter = 0) {
    super(message);
    this.status = status;
    this.field = field;
    this.retryAfter = retryAfter;
  }
}

// ---------------------------------------------------------------- login of the product

// What the page's login flow gives the requests (setRequestAuth).  header(password): value of the Authorization
// header for `password`, or for the remembered login when it is null; '' = none.  refused(status): a request without
// an explicit `password` got 401 or 403.  hint: message of a 401.  Without a flow no request carries a login.
var requestAuth = { header: () => '', refused: () => {}, hint: '' };

// Called once by the page's login flow, while the scripts load (before the first request).
function setRequestAuth(hooks) {
  requestAuth = hooks;
}

// Extra headers of the product (requestAuth.headers, optional: returns an object name -> value) through
// `set(name, value)`.  Goes with every request that carries the login, so the login itself always wins.
function setExtraHeaders(set) {
  if (typeof requestAuth.headers !== 'function') return;
  for (const [name, value] of Object.entries(requestAuth.headers() || {})) set(name, value);
}

// Sends one request with a time limit and returns the parsed JSON answer; throws ApiError with the
// Polish message of the panel (or of the connection problem).  `binary`: the answer is raw data,
// returned as { buffer, etag }, or { notModified: true } for 304 when `etag` was sent as If-None-Match.
// `body` is sent as JSON, `plain` (without `body`) as plain text.  The remembered login goes with
// every request that changes state and with `auth` reads (backup,
// core dump); `password` replaces it (a login check).  A refusal of a request without `password` tells
// the login flow (requestAuth.refused).  `keepalive`: the request outlives the page (a stop sent
// while the page goes away).  `cache`: the fetch() cache mode, 'no-store' by default; 'no-cache' lets the browser keep
// a JSON reply the firmware sent with an ETag and revalidate it (a 304 then comes back as the kept reply).
// A state change answered 401 opens the login sheet of the page shell and is sent once more after a successful
// login; a cancelled login or a second 401 throws the ApiError (contract 12.3).  This is the unqueued path; api()
// keeps its own retry outside the queue slot (apiRetry).
async function request(path, opts = {}) {
  try {
    return await requestOnce(path, opts);
  } catch (e) {
    if (!loginRetry(e, opts) || !(await openLogin(pageText('shellReasonRequest')))) throw e;
    return requestOnce(path, opts);
  }
}

// True when error `e` of a request with options `opts` may be retried after a login from the page shell: a state
// change answered 401, without an explicit `password`, on a page with the shell (openLogin of shell.js).  The retry
// runs once: a second 401 is thrown to the caller (no loop).
function loginRetry(e, { method = 'GET', password = null } = {}) {
  return e instanceof ApiError && e.status === 401 && method !== 'GET' && password === null &&
    typeof openLogin === 'function';
}

// One attempt of request() (same options, no retry).
async function requestOnce(path, { method = 'GET', body, plain, timeout = REQUEST_TIMEOUT_MS, binary = false,
  etag = null, auth = false, password = null, keepalive = false, cache = 'no-store' } = {}) {
  const ctrl = new AbortController();
  const timer = setTimeout(() => ctrl.abort(), timeout);
  try {
    const opts = requestOptions({ method, body, plain, etag, auth, password, keepalive, cache }, ctrl.signal);
    const res = await fetch(path, opts);
    if (binary && res.status === 304) return { notModified: true };
    if (binary && res.ok) return { buffer: await res.arrayBuffer(), etag: res.headers.get('ETag') };
    return await readAnswer(res, password);
  } catch (e) {
    if (e.name === 'AbortError') throw new ApiError(0, pageText('netNoAnswer'));
    if (e instanceof ApiError) throw e;
    throw new ApiError(0, pageText('netNoLink'));
  } finally {
    clearTimeout(timer);
  }
}

// fetch() options of a request (see request()): the login for a state change, an `auth` read or a given
// `password`, a JSON or plain text body, the ETag of a cached binary, the cache mode (default 'no-store').
function requestOptions({ method, body, plain, etag, auth, password, keepalive, cache = 'no-store' }, signal) {
  const opts = { method, signal, cache, headers: {}, keepalive };
  if (method !== 'GET' || auth || password !== null) {
    setExtraHeaders((name, value) => { opts.headers[name] = value; });
    const login = requestAuth.header(password);
    if (login) opts.headers.Authorization = login;
  }
  if (body !== undefined) {
    opts.headers['Content-Type'] = 'application/json';
    opts.body = JSON.stringify(body);
  } else if (plain !== undefined) {
    // A plain text body (the MQTT CA certificate).
    opts.headers['Content-Type'] = 'text/plain';
    opts.body = plain;
  }
  if (etag) opts.headers['If-None-Match'] = etag;
  return opts;
}

// Reads the JSON answer `res` (a text that is not JSON becomes { error: text }); an error status throws ApiError
// with the panel's message, and a refused login (401/403, without an explicit `password`) tells the login flow.
async function readAnswer(res, password) {
  const text = await res.text();
  let data = null;
  if (text) {
    try { data = JSON.parse(text); } catch { data = { error: text }; }
  }
  if (res.ok) return data;
  const msg = (res.status === 401 && requestAuth.hint) || (data && data.error) ||
    pageText('netHttpStatus', { status: res.status });
  if ((res.status === 401 || res.status === 403) && password === null) requestAuth.refused(res.status);
  throw new ApiError(res.status, msg, data && data.field, retryAfterOf(res));
}

// Whole seconds of the Retry-After header of answer `res` (the login lockout, src/web/auth.cpp); 0 when absent or not
// a number of seconds.
function retryAfterOf(res) {
  const raw = res.headers && res.headers.get ? res.headers.get('Retry-After') : null;
  const sec = Number(raw);
  return raw && Number.isInteger(sec) && sec > 0 ? sec : 0;
}

var queue = Promise.resolve();

// Queues one attempt behind the previous request (one request at a time) and returns its result.
function enqueue(path, opts) {
  const run = () => requestOnce(path, opts);
  const p = queue.then(run, run);
  queue = p.catch(() => {});
  return p;
}

// Queues a request behind the previous one (one request at a time) and returns its result.  A state change answered
// 401 opens the login sheet after its queue slot is released, so the login hook may itself use api() and other queued
// requests go on; after a successful login the request is queued once more as a new item (a second 401 or a cancelled
// login throws the ApiError, contract 12.3, 0.10.4).
async function api(path, opts = {}) {
  try {
    return await enqueue(path, opts);
  } catch (e) {
    if (!loginRetry(e, opts) || !(await openLogin(pageText('shellReasonRequest')))) throw e;
    return enqueue(path, opts);
  }
}

// Downloads `path` with the login (backup, core dump) and saves it as `name`; a failure is a toast.
async function downloadFile(path, name) {
  try {
    const r = await api(path, { binary: true, auth: true, timeout: 30000 });
    const url = URL.createObjectURL(new Blob([r.buffer]));
    const a = h('a', { href: url, download: name });
    document.body.append(a);
    a.click();
    a.remove();
    setTimeout(() => URL.revokeObjectURL(url), 10000);
  } catch (e) {
    toast(pageText('downloadFailed', { reason: e.message }), 'err', 7000);
  }
}

// ---------------------------------------------------------------- formatowanie

// Number in Polish format with `digits` decimals.
var nf = (v, digits = 0) => v.toLocaleString(PAGE_TEXTS.locale,
  { minimumFractionDigits: digits, maximumFractionDigits: digits });

// Duration in seconds as Polish text ("2 h 5 min"); "–" when unknown.
function fmtDuration(s) {
  if (s === null || s === undefined || s < 0) return '–';
  const d = Math.floor(s / 86400);
  const hh = Math.floor((s % 86400) / 3600);
  const m = Math.floor((s % 3600) / 60);
  const sec = Math.floor(s % 60);
  if (d) return `${d} d ${hh} h`;
  if (hh) return `${hh} h ${m} min`;
  if (m) return sec ? `${m} min ${sec} s` : `${m} min`;
  return `${sec} s`;
}

// Size in bytes as Polish text (B, KB, MB); "–" when unknown.
function fmtBytes(b) {
  if (b === undefined || b === null) return '–';
  if (b >= 1048576) return nf(b / 1048576, 2) + ' MB';
  if (b >= 1024) return nf(b / 1024, 1) + ' KB';
  return b + ' B';
}

// Polish plural form of `n`: `one` (1), `few` (2-4 except 12-14) or `many`.
function plural(n, one, few, many) {
  if (n === 1) return one;
  const d = n % 10;
  const t = n % 100;
  return d >= 2 && d <= 4 && (t < 12 || t > 14) ? few : many;
}

// Local time "hh:mm" of a Date.
function hhmm(date) {
  return date.toLocaleTimeString(PAGE_TEXTS.locale, { hour: '2-digit', minute: '2-digit' });
}

var NET_MODES = { sta: 'klient Wi-Fi', ap: 'punkt dostępowy', connecting: 'łączenie…', off: 'wyłączona',
  eth: 'Ethernet' };
var RESET_NAMES = [
  ['power-on', 'włączenie zasilania'], ['external reset', 'przycisk reset'],
  ['software restart', 'restart programowy'],
  ['panic/exception', 'awaria (wyjątek)'], ['interrupt watchdog', 'watchdog przerwań'],
  ['task watchdog', 'watchdog zadań'], ['other watchdog', 'watchdog'], ['deep sleep wake', 'wybudzenie z uśpienia'],
  ['brownout', 'spadek napięcia'], ['usb reset', 'reset przez USB'], ['jtag reset', 'reset przez JTAG'],
  ['unknown', 'nieznana'],
];
// Names only the product knows, given by the product's page script with setPageNames() while loading: `restart` the
// restart reasons after "restart: " (resetName), `owners` the owner module tags of the memory page (memOwner).
var pageNames = { restart: {}, owners: {} };

// Takes the product's names (see pageNames).
function setPageNames(names) {
  pageNames = names;
}

// Polish name of a reset reason reported by the panel: "restart: <reason>" as the restart reason, a
// known leading name replaced with the rest kept; anything else unchanged (lib/status_text does the
// same for the panel screen).
function resetName(text) {
  if (!text) return '–';
  if (text.startsWith('restart: ')) return pageNames.restart[text.slice('restart: '.length)] || text;
  for (const [k, v] of RESET_NAMES) {
    const rest = text.slice(k.length);
    if (text.startsWith(k) && (rest === '' || rest.startsWith(' '))) return v + rest;
  }
  return text;
}

// Number of signal bars (0-4) of an RSSI in dBm.
function signalBars(rssi) {
  // progi jak lib/wifi_scan_list (signal_bars)
  if (rssi >= -55) return 4;
  if (rssi >= -67) return 3;
  if (rssi >= -75) return 2;
  if (rssi >= -85) return 1;
  return 0;
}
var SIGNAL_WORDS = ['Brak sygnału', 'Bardzo słaby sygnał', 'Słaby sygnał', 'Dobry sygnał',
  'Bardzo dobry sygnał'];

// Sets the text of element `id` only when it changed ("–" for an empty value).
function setText(id, value) {
  const el = document.getElementById(id);
  const t = value === undefined || value === null || value === '' ? '–' : String(value);
  if (el && el.textContent !== t) el.textContent = t;
}

// Shows a message line with an optional kind ("ok", "err").
function setMsg(el, text, kind = '') {
  el.textContent = text;
  el.className = 'msg' + (kind ? ' ' + kind : '');
}

// ---------------------------------------------------------------- powiadomienia i okno

// Shows a short notice for `ms` milliseconds; kind "err" is announced as an alert.
function toast(text, kind = '', ms = 4500) {
  const t = h('div', { class: 'toast' + (kind ? ' ' + kind : ''), role: kind === 'err' ? 'alert' : 'status', text });
  // a tap closes the notice and goes nowhere else (no control under it gets it, R04-39)
  t.addEventListener('click', e => {
    e.stopPropagation();
    t.remove();
  });
  $('#toasts').append(t);
  setTimeout(() => t.remove(), ms);
}

// Tail of the ask() queue (null while no dialog is open or waiting).
var askTail = null;

// Confirmation dialog instead of confirm(); resolves true for OK.  body: paragraphs (strings) or nodes.
// confirmText: text the operator must type before OK is enabled (operations that cannot be undone).
// Calls are serial (R04-14): a call made while a dialog is open is filled and shown only after that one closed, and
// each call has its own answer.
function ask(opts) {
  const mine = askTail ? askTail.then(() => askShow(opts)) : askShow(opts);
  const tail = mine.then(() => {}, () => {});
  askTail = tail;
  tail.then(() => { if (askTail === tail) askTail = null; });
  return mine;
}

// Fills and shows #dlg for one ask() call; resolves true for OK.  The OK button reads `ok`; without it page text
// askConfirm, or askClose for a dialog without Cancel (0.37.0: no generic "OK").
function askShow({ title, body = [], ok = '', danger = false, cancel = true, confirmText = '', confirmLabel = '' }) {
  const dlg = $('#dlg');
  $('#dlg-title').textContent = title;
  $('#dlg-body').replaceChildren(...body.map(b => (typeof b === 'string' ? h('p', { text: b }) : b)));
  const okBtn = $('#dlg-ok');
  okBtn.textContent = ok || pageText(cancel ? 'askConfirm' : 'askClose');
  dlg.classList.toggle('danger', danger);
  $('button[value=cancel]', dlg).hidden = !cancel;
  const box = $('#dlg-confirm');
  const input = $('#dlg-input');
  box.hidden = !confirmText;
  input.value = '';
  $('#dlg-input-label').textContent = confirmLabel;
  okBtn.disabled = !!confirmText;
  input.oninput = () => { okBtn.disabled = input.value.trim() !== confirmText; };
  // Enter w polu nie może wybrać pierwszego przycisku formularza („Anuluj”)
  input.onkeydown = e => {
    if (e.key !== 'Enter') return;
    e.preventDefault();
    if (!okBtn.disabled) dlg.close('ok');
  };
  return new Promise(resolve => {
    dlg.addEventListener('close', () => resolve(dlg.returnValue === 'ok'), { once: true });
    dlg.returnValue = '';
    dlg.showModal();
    (confirmText ? input : (cancel ? $('button[value=cancel]', dlg) : okBtn)).focus();
  });
}

// ---------------------------------------------------------------- theme

var THEMES = ['auto', 'light', 'dark', 'graphite', 'ink', 'crystal'];
var THEME_NAMES = { auto: 'systemowy', light: 'jasny', dark: 'ciemny', graphite: 'grafit', ink: 'tusz',
  crystal: 'kryształ' };
var THEME_ICON = { auto: 'M12 3.5a8.5 8.5 0 0 1 0 17z', light: '',
  dark: 'M12 3.5a8.5 8.5 0 1 0 0 17a8.5 8.5 0 1 0 0-17z', graphite: 'M5 5h14v14H5z',
  ink: 'M3 15c5-3 11-4 18-5', crystal: 'M12 3l7 9-7 9-7-9z' };
var THEME_QUERY = matchMedia('(prefers-color-scheme: dark)');

// Applies a theme mode (one of THEMES): data-theme-mode keeps the choice, data-theme the theme in effect (the mode;
// "auto" follows the system as light or dark), which platform.css reads (graphite and ink since 0.36.0, crystal since 0.37.0); updates the
// theme button.
function applyTheme(mode) {
  const root = document.documentElement;
  root.dataset.themeMode = mode;
  if (mode === 'auto') root.dataset.theme = THEME_QUERY.matches ? 'dark' : 'light';
  else root.dataset.theme = mode;
  // Browser bar in the page colour: --plate of the theme in effect, read from the style sheet.
  $('meta[name="theme-color"]').setAttribute('content', getComputedStyle(root).getPropertyValue('--plate').trim());
  const b = $('#theme');
  const label = pageText('themeLabel', { name: THEME_NAMES[mode] });
  b.setAttribute('aria-label', label);
  b.title = label;
  // The shell's button keeps its one icon and shows the mode as text (visible from 960 px; none with the theme
  // sheet); an older button without a text label changes its icon per mode.
  const text = $('.lbl', b);
  if (text) text.textContent = label;
  if (!b.hasAttribute('data-fixed-icon')) $('path', b).setAttribute('d', THEME_ICON[mode]);
}

// Theme mode chosen by the operator ("dark" when none is chosen: dark by default, web/design.md, op. 2026-11-07).
function currentTheme() {
  const mode = document.documentElement.dataset.themeMode;
  return THEMES.includes(mode) ? mode : 'dark';
}

// The system switched between light and dark: the "auto" mode follows it without a reload.
THEME_QUERY.addEventListener('change', () => {
  if (currentTheme() === 'auto') applyTheme('auto');
});

// ---------------------------------------------------------------- pages

// Name of the page on show; the shared pages poll only while theirs is on show, the product's page script switches it.
var activeTab = 'status';

// ---------------------------------------------------------------- disclosures and quick navigation

// "i" buttons of the setting rows: each toggles the long explanation named by its aria-controls
// (hidden paragraph) and keeps aria-expanded in step.  Call once at start.
function initInfo() {
  $$('button.info').forEach(b => b.addEventListener('click', () => {
    const body = document.getElementById(b.getAttribute('aria-controls'));
    if (!body) return;
    body.hidden = !body.hidden;
    b.setAttribute('aria-expanded', String(!body.hidden));
  }));
}

// Scrolls to the element of a jump link without putting it in the address (the address holds the page)
// and moves the focus there; smooth only without reduced motion.
function jumpTo(target) {
  const smooth = !matchMedia('(prefers-reduced-motion: reduce)').matches;
  target.scrollIntoView({ block: 'start', behavior: smooth ? 'smooth' : 'auto' });
  target.focus({ preventScroll: true });
}
