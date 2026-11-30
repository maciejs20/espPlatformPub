// WebSocket push of the device status (docs/contract.md section 16): the page opens GET /api/ws and takes every pushed
// status document in place of a polled one; when the socket fails, is refused, goes silent or closes, the page polls
// again and a new socket is tried only after a wait that doubles up to PUSH_RETRY_MAX_MS.  The product's page script
// decides when to try (resume()) and does the polling; this file only drives the socket.
'use strict';

// First and longest wait before a new socket after a failed, refused or closed one; the wait doubles after each
// failure and starts again from the first after a socket that delivered.
var PUSH_RETRY_MIN_MS = 5000;
var PUSH_RETRY_MAX_MS = 60000;

// Creates the status push of a page.  `o`:
//   staleMs      a socket without a message for this long is closed (the server stopped pushing)
//   onStatus(s)  a pushed status document (parsed JSON)
//   onLive()     the first document of a socket arrived: polling must stop
//   onDown()     a socket that delivered ended: polling must start again at once
//   url          socket address (default ws:// or wss:// of the page's host, /api/ws)
//   env          optional {WebSocket, setTimeout, clearTimeout, now} (tests)
// Returns {live(), resume(), stop()}: live() is true while the socket delivers; resume() opens a socket when none is
// open and the retry wait has passed (true when it opened one); stop() closes the socket without a failure (a hidden
// page, an operation with its own polling).  A browser without WebSocket never opens one.
function createStatusPush(o) {
  const env = o.env || {};
  const Socket = env.WebSocket || (typeof WebSocket === 'function' ? WebSocket : null);
  const later = env.setTimeout || setTimeout;
  const cancel = env.clearTimeout || clearTimeout;
  const now = env.now || (() => Date.now());
  let ws = null;
  let live = false;
  let failures = 0;
  let retryAt = 0;
  let staleTimer = null;

  // Address of the push on the page's own host.
  function address() {
    return `${location.protocol === 'https:' ? 'wss:' : 'ws:'}//${location.host}/api/ws`;
  }

  // (Re)starts the silence limit of the open socket.
  function armStale() {
    cancel(staleTimer);
    staleTimer = later(() => { if (ws) ws.close(); }, o.staleMs);
  }

  // Detaches and closes the socket `w`; no event of it reaches the page afterwards.
  function drop(w) {
    w.onopen = w.onmessage = w.onclose = w.onerror = null;
    try { w.close(); } catch { /* already closed */ }
  }

  // The socket ended (closed by either side, refused, failed, silent): one more failure, the next try after the
  // doubled wait, and polling back when it had delivered.
  function ended() {
    cancel(staleTimer);
    staleTimer = null;
    const delivered = live;
    if (ws) drop(ws);
    ws = null;
    live = false;
    failures++;
    retryAt = now() + Math.min(PUSH_RETRY_MAX_MS, PUSH_RETRY_MIN_MS * 2 ** (failures - 1));
    if (delivered && o.onDown) o.onDown();
  }

  // One pushed document; a frame that is not JSON ends the socket like a failure.
  function message(ev) {
    let s;
    try { s = JSON.parse(ev.data); } catch { ended(); return; }
    if (!live) {
      live = true;
      failures = 0;
      if (o.onLive) o.onLive();
    }
    armStale();
    o.onStatus(s);
  }

  return {
    live: () => live,
    resume() {
      if (!Socket || ws || now() < retryAt) return false;
      try {
        ws = new Socket(o.url || address());
      } catch {
        ws = null;
        ended();
        return false;
      }
      ws.onmessage = message;
      ws.onclose = ended;
      ws.onerror = ended;
      armStale();
      return true;
    },
    stop() {
      cancel(staleTimer);
      staleTimer = null;
      if (ws) drop(ws);
      ws = null;
      live = false;
    },
  };
}
