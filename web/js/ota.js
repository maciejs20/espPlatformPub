// "Aktualizacja firmware" of the "Serwis" tab: picks the image file (picker or drop), sends it to
// POST /api/ota (docs/api.md "OTA") with the upload progress, waits for the restart of the panel and
// offers "Wgraj mimo to" (?force=1) only when the panel rejected the image for the project marker alone.
// Below it "Grafika i czcionki (assets.bin)": POST /api/ota/assets (0.3.26), put into use without a restart, with
// the image now on the panel (/api/status assets.version and assets.checksum).
// ---------------------------------------------------------------- OTA

var otaFile = null; // the picked image file, null before a pick
var assetsFile = null; // the picked assets.bin, null before a pick
// Product part of the firmware upload (docs/contract.md 4.2): query() returns text for the query of /api/ota, refused
// sees a refusal with 409 and field "product".  The defaults leave the upload as it is without a product's part.
var otaProduct = { query: () => '', refused: null };

// Called once by the product's page script, while the scripts load; a hook left out keeps its default.
function setOtaProduct(hooks) {
  otaProduct = Object.assign({}, otaProduct, hooks);
}

// Address of the firmware upload: `force` skips the marker check, `query` is the product's text ('' for none).
function otaUploadUrl(force, query) {
  const parts = (force ? ['force=1'] : []).concat(query ? [query] : []);
  return '/api/ota' + (parts.length ? '?' + parts.join('&') : '');
}

// True for the refusal the product's firmware decides on (web::ota_hook_accept): 409 with field "product".
function isProductRefusal(status, field) {
  return status === 409 && field === 'product';
}

// Text added behind a refused upload by the product's hook; '' for any other refusal or without a hook.  `resend`
// sends the same image again, asking query() anew.
function productRefusalHint(status, text, field, resend) {
  if (!isProductRefusal(status, field) || typeof otaProduct.refused !== 'function') return '';
  return otaProduct.refused(text, resend) || '';
}

// Opens a POST of an image to `url` with the remembered login and the progress drawn on `bar` and in `msg`
// (`checking`: the text once all bytes are sent).  Returns the XHR; the caller sets onload/onerror and sends.
function openImageUpload(url, bar, msg, checking) {
  const fill = $('span', bar);
  const xhr = new XMLHttpRequest();
  xhr.open('POST', url);
  xhr.setRequestHeader('Content-Type', 'application/octet-stream');
  // The remembered login, like every other state change (util.js request).
  setExtraHeaders((name, value) => xhr.setRequestHeader(name, value));
  const login = requestAuth.header(null);
  if (login) xhr.setRequestHeader('Authorization', login);
  xhr.timeout = OTA_TIMEOUT_MS;
  xhr.upload.onprogress = e => {
    if (!e.lengthComputable) return;
    const pct = Math.round((e.loaded / e.total) * 100);
    fill.style.transform = `scaleX(${pct / 100})`;
    setMsg(msg, pct < 100 ? pageText('uploadPercent', { pct }) : checking);
    bar.classList.toggle('busy', pct >= 100);
  };
  bar.hidden = false;
  fill.style.transform = 'scaleX(0)';
  setMsg(msg, pageText('uploadStart'));
  return xhr;
}

// The panel's reason of a refused upload: {error, field} of the JSON answer (field '' without one).  A 401 or 403
// goes to the product's login flow (requestAuth.refused, docs/contract.md 4.1), and a 401 shows the product's hint
// when it has one, as api() does.
function uploadRejection(xhr) {
  let text = xhr.responseText;
  let field = '';
  try {
    const err = JSON.parse(text);
    text = err.error || text;
    field = err.field || '';
  } catch { /* plain text answer */ }
  if (xhr.status === 401 || xhr.status === 403) requestAuth.refused(xhr.status);
  if (xhr.status === 401 && requestAuth.hint) text = requestAuth.hint;
  return { text, field };
}

// Takes the picked file (or none): file name and size in the drop zone, "Wgraj" enabled with a file,
// the force button and the message cleared.
function pickFirmware(file) {
  otaFile = file || null;
  const drop = $('#drop');
  drop.classList.toggle('has-file', !!otaFile);
  setText('drop-main', otaFile ? otaFile.name : pageText('dropBefore') + 'firmware.bin' + pageText('dropAfter'));
  setText('drop-sub', otaFile ? fmtBytes(otaFile.size) : pageText('otaDropSub'));
  if (!otaFile) {
    $('#drop-main').replaceChildren(pageText('dropBefore'), h('b', { text: 'firmware.bin' }), pageText('dropAfter'));
  }
  $('#ota-send').disabled = !otaFile;
  $('#ota-force').hidden = true;
  setMsg($('#ota-msg'), '');
}

// Sends the picked image (`force`: skip the project marker check) with the status polling held; on
// success waits for the restart and reloads the page, on a rejection shows the panel's reason.
function uploadFirmware(force) {
  const file = otaFile;
  const msg = $('#ota-msg');
  const bar = $('#ota-progress');
  const send = $('#ota-send');
  const forceBtn = $('#ota-force');
  if (!file) return;
  if (file.size < 1024) { setMsg(msg, pageText('otaTooSmall'), 'err'); return; }

  holdPolling = true;
  clearTimeout(statusTimer);
  const xhr = openImageUpload(otaUploadUrl(force, otaProduct.query()), bar, msg,
    pageText('otaChecking'));
  // Ends the upload state of the controls and shows `text`.
  const finish = (text, kind) => {
    send.disabled = false;
    bar.classList.remove('busy');
    setMsg(msg, text, kind);
  };
  // Answer of the panel: 200 = written and verified, anything else = rejected with a reason.
  xhr.onload = async () => {
    if (xhr.status === 200) {
      bar.hidden = true;
      finish(pageText('otaDone'), 'ok');
      send.disabled = true;
      // No seconds in the text: a probe can block up to its request timeout, so a counter would jump or stand still.
      const back = await waitForRestart(() => setMsg(msg, pageText('otaWaiting'), 'ok'));
      if (back) {
        setMsg(msg, pageText('otaBack', { version: lastStatus.device.version }), 'ok');
        setTimeout(() => location.reload(), 1500);
      } else {
        finish(pageText('otaNotBack'), 'err');
      }
      return;
    }
    holdPolling = false;
    pollStatus();
    const { text, field } = uploadRejection(xhr);
    // ?force=1 skips only the project marker check (field "force"); for any other reason it cannot help.
    const canForce = xhr.status === 400 && field === 'force' && !force;
    const hint = canForce ? pageText('otaForceHint')
      : productRefusalHint(xhr.status, text, field, () => uploadFirmware(force));
    finish(pageText('uploadRejected', { text, hint }), 'err');
    forceBtn.hidden = !canForce;
  };
  // Upload broken off on the way (network, time limit): polling back on, reason shown.
  const fail = text => { holdPolling = false; pollStatus(); finish(text, 'err'); };
  xhr.onerror = () => fail(pageText('otaBroken'));
  xhr.ontimeout = () => fail(pageText('otaTimeout'));
  send.disabled = true;
  forceBtn.hidden = true;
  xhr.send(file);
}

// "Wgraj mimo to": the image has no marker of this project, so it may come from another device; sends
// it with ?force=1 only after a confirmation.
async function forceFirmware() {
  const ok = await ask({
    title: pageText('otaForceTitle'),
    body: [
      pageText('otaForceBody1'),
      pageText('otaForceBody2'),
    ],
    ok: pageText('otaForceOk'),
    danger: true,
  });
  if (ok) uploadFirmware(true);
}

// Takes the picked assets.bin (or none): file name and size in its drop zone, "Wgraj" enabled with a file.
function pickAssets(file) {
  assetsFile = file || null;
  $('#assets-drop').classList.toggle('has-file', !!assetsFile);
  const hint = pageText('assetsDropSub');
  setText('assets-drop-sub', assetsFile ? fmtBytes(assetsFile.size) : hint);
  if (assetsFile) setText('assets-drop-main', assetsFile.name);
  else {
    $('#assets-drop-main').replaceChildren(pageText('dropBefore'), h('b', { text: 'assets.bin' }),
      pageText('dropAfter'));
  }
  $('#assets-send').disabled = !assetsFile;
  setMsg($('#assets-msg'), '');
}

// Sends the picked assets.bin; the panel checks, writes and puts it into use without a restart, so the answer
// ends the upload and the next status shows the new image.
function uploadAssets() {
  const file = assetsFile;
  const msg = $('#assets-msg');
  const bar = $('#assets-progress');
  const send = $('#assets-send');
  if (!file) return;
  if (file.size < 64) { setMsg(msg, pageText('assetsTooSmall'), 'err'); return; }
  const xhr = openImageUpload('/api/ota/assets', bar, msg, pageText('assetsChecking'));
  // Ends the upload state of the controls, shows `text` and fetches the new status.
  const finish = (text, kind) => {
    send.disabled = false;
    bar.classList.remove('busy');
    bar.hidden = true;
    setMsg(msg, text, kind);
    pollStatus();
  };
  // Answer of the panel: 200 = written, checked and in use; anything else = refused with a reason.
  xhr.onload = () => {
    if (xhr.status === 200) {
      let r = {};
      try { r = JSON.parse(xhr.responseText); } catch { /* the status poll shows the image anyway */ }
      finish(pageText(r.checksum ? 'assetsDone' : 'assetsDoneNoSum',
        { version: r.version, checksum: r.checksum }), 'ok');
      return;
    }
    finish(pageText('uploadRejected', { text: uploadRejection(xhr).text, hint: '' }), 'err');
  };
  xhr.onerror = () => finish(pageText('assetsBroken'), 'err');
  xhr.ontimeout = () => finish(pageText('assetsTimeout'), 'err');
  send.disabled = true;
  xhr.send(file);
}

// Line "Na panelu" of the assets form from /api/status assets: the format version and the content checksum of the
// image in use, or why there is none.  Nothing without the object (board without the assets feature).
function renderAssetsOta(a) {
  const el = $('#assets-now');
  if (!el) return;
  if (!a) { el.textContent = ''; return; }
  if (a.state === 'ok' || a.state === 'incomplete') {
    // an empty checksum (allowed by the API) leaves out the checksum part instead of "suma kontrolna ." (D24)
    const p = { version: a.version, checksum: a.checksum };
    if (a.state === 'incomplete') {
      el.textContent = a.checksum ? pageText('assetsNowIncomplete', p) : pageText('assetsNowIncompleteNoSum', p);
    } else {
      el.textContent = a.checksum ? pageText('assetsNowOk', p) : pageText('assetsNowOkNoSum', p);
    }
  } else if (a.state === 'updating') {
    el.textContent = pageText('assetsNowUpdating');
  } else {
    el.textContent = pageText('assetsNowMissing');
  }
}
