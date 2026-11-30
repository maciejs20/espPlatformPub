// "Pamięć" page (GET /api/memory, docs/api.md): internal RAM and PSRAM cards (figure, stacked bar,
// facts, block table sorted by size: the largest kMemTopBlocks by name, the smaller ones in one row, then the
// unattributed rest), the flash card, folded (image, XIP pages,
// NVS, partitions), the task stacks card (0.2.7) and the boot memory breakdown card (internal RAM taken by each start
// step, Z-515, folded too).  Refreshed every STATUS_PERIOD_MS only while the page is shown and the window visible.

var memTimer = null;

// Blocks listed by name in a heap card; the smaller ones share one "Pozostałe zgłoszone" row (operator 2026-11-16).
const kMemTopBlocks = 12;

// Hex offset of a partition ("0x10000").
function memHex(n) {
  return '0x' + Number(n || 0).toString(16);
}

// Share of `part` in `whole` as a CSS width ("0%" for an empty whole), at most 100%.
function memPct(part, whole) {
  if (!whole) return '0%';
  return Math.min(100, (100 * part) / whole).toFixed(2) + '%';
}

// Owner label for `tag` (the tag itself when it has no Polish name).
function memOwner(tag) {
  return pageNames.owners[tag] || tag || '–';
}

// "count × item" text of a block row, '' when it is a single block of its own size.
function memCount(b) {
  if (b.item_bytes && b.count > 1) return `${b.count} × ${fmtBytes(b.item_bytes)}`;
  if (b.count > 1) return `${b.count} ${pagePlural('memBlockForms', b.count)}`;
  if (b.max_count) return pageText('memOf', { used: b.count, total: b.max_count });
  return '';
}

// One table row: block name and owner, its count line and its size (peak and limit for a budgeted heap).
function memRow(b) {
  const extra = [memCount(b)];
  if (b.max_count && b.count > 1) extra.push(pageText('memMax', { count: b.max_count }));
  if (b.limit) extra.push(pageText('memPeakLimit', { peak: fmtBytes(b.peak), limit: fmtBytes(b.limit) }));
  return h('tr', {},
    h('th', { scope: 'row' },
      h('span', { class: 'mem-name mono', translate: 'no', text: b.name }),
      h('span', { class: 'mem-meta', text: [memOwner(b.owner), ...extra.filter(Boolean)].join(' · ') })),
    h('td', { class: 'num', text: fmtBytes(b.bytes) }));
}

// Stacked bar of a heap (listed blocks | unattributed | free) with its text legend for screen readers.
function memBar(m) {
  const label = pageText('memBarLabel', { listed: fmtBytes(m.listed),
    other: fmtBytes(m.unattributed), free: fmtBytes(m.free), total: fmtBytes(m.total) });
  return [
    h('div', { class: 'mem-bar', role: 'img', 'aria-label': label },
      h('span', { class: 'seg-listed', style: `width:${memPct(Math.min(m.listed, m.used), m.total)}` }),
      h('span', { class: 'seg-other', style: `width:${memPct(m.unattributed, m.total)}` })),
    h('ul', { class: 'mem-key', 'aria-hidden': 'true' },
      h('li', { class: 'k-listed' }, pageText('memKeyListed'),
        h('b', { class: 'num', text: fmtBytes(Math.min(m.listed, m.used)) })),
      h('li', { class: 'k-other' }, pageText('memKeyOther'), h('b', { class: 'num', text: fmtBytes(m.unattributed) })),
      h('li', { class: 'k-free' }, pageText('memKeyFree'), h('b', { class: 'num', text: fmtBytes(m.free) })))
  ];
}

// Key-value list from [label, value] pairs (pairs with an undefined value are skipped).
function memFacts(pairs) {
  return h('dl', { class: 'facts' }, pairs.filter(p => p[1] !== undefined)
    .flatMap(([k, v]) => [h('dt', { text: k }), h('dd', { class: 'num', text: v })]));
}

// Heap card `id` from section `m` of the answer; `extra` adds facts (PSRAM: the XIP copy).
function renderHeap(id, title, m, extra = []) {
  const card = document.getElementById(id);
  if (!m || !m.total) {
    card.replaceChildren(h('h2', { text: title }), h('p', { class: 'hint', text: pageText('memAbsent') }));
    return;
  }
  const blocks = (m.blocks || []).slice().sort((a, b) => (b.bytes || 0) - (a.bytes || 0));
  const small = blocks.slice(kMemTopBlocks);
  const rows = blocks.slice(0, kMemTopBlocks).map(memRow);
  if (small.length) {
    rows.push(h('tr', { class: 'mem-small' },
      h('th', { scope: 'row' }, h('span', { class: 'mem-name', text: pageText('memSmall') }),
        h('span', { class: 'mem-meta', text: `${small.length} ${pagePlural('memBlockForms', small.length)}` })),
      h('td', { class: 'num', text: fmtBytes(small.reduce((sum, b) => sum + (b.bytes || 0), 0)) })));
  }
  rows.push(h('tr', { class: 'mem-rest' },
    h('th', { scope: 'row' }, h('span', { class: 'mem-name', text: pageText('memRest') }),
      h('span', { class: 'mem-meta', text: pageText('memRestMeta') })),
    h('td', { class: 'num', text: fmtBytes(m.unattributed) })));
  card.replaceChildren(
    h('div', { class: 'mem-head' },
      h('h2', { text: title }),
      h('p', { class: 'mem-figure' }, h('b', { class: 'num', text: fmtBytes(m.used) }),
        h('span', { text: pageText('memUsedOf', { total: fmtBytes(m.total) }) }))),
    ...memBar(m),
    memFacts([
      [pageText('memLargest'), fmtBytes(m.largest)],
      [pageText('memMinFree'), fmtBytes(m.min_free)],
      ...extra
    ]),
    h('table', { class: 'mem-tbl' },
      h('caption', { class: 'sr-only', text: pageText('memBlocksCaption', { title }) }),
      h('thead', {}, h('tr', {},
        h('th', { scope: 'col', text: pageText('memColBlock') }),
        h('th', { scope: 'col', class: 'num', text: pageText('memColSize') }))),
      h('tbody', {}, rows)));
}

// "N stron × 64 KB" text of an XIP section, or "nie" when the SDK runs it from flash.
function memXip(inPsram, pages, pageBytes) {
  return inPsram ? `${pages} ${pagePlural('memPageForms', pages)} × ${fmtBytes(pageBytes)}` : pageText('memNo');
}

// One partition row: label with type/subtype, offset, size and what it holds (image, file system, assets).
function partRow(p) {
  let held = '';
  if (p.image_bytes !== undefined) held = pageText('memPartImage', { size: fmtBytes(p.image_bytes) });
  else if (p.assets_used !== undefined) {
    held = p.assets_used ? pageText('memPartAssets', { size: fmtBytes(p.assets_used) })
      : pageText('memPartEmpty');
  }
  // The used figure is cached by the firmware (Z-752): its age is named once it is a second or more old.
  else if (p.fs_total !== undefined) {
    held = pageText('memOf', { used: fmtBytes(p.fs_used), total: fmtBytes(p.fs_total) })
      + (p.fs_age_s ? pageText('memPartAge', { sec: p.fs_age_s }) : '');
  }
  else if (p.type === 'app') held = pageText('memPartEmpty');
  return h('tr', {},
    h('th', { scope: 'row' },
      h('span', { class: 'mem-name mono', translate: 'no', text: p.label }),
      p.running ? h('span', { class: 'tag set', text: pageText('memPartRunning') }) : null,
      h('span', { class: 'mem-meta', translate: 'no', text: `${p.type} / ${p.subtype} · ${memHex(p.offset)}` })),
    h('td', { class: 'num', text: held || '–' }),
    h('td', { class: 'num', text: fmtBytes(p.size) }));
}

// PSRAM saved by the assets partition (D-47): rodata pages before and after the move, or why there is none.
function memAssetsSaved(xip) {
  if (!xip.rodata_in_psram) return pageText('memNotApplicable');
  if (!xip.assets_moved_bytes) return pageText('memAssetsUnused');
  return pageText('memAssetsSaved', { moved: fmtBytes(xip.assets_moved_bytes),
    before: xip.rodata_pages_before, after: xip.rodata_pages, saved: fmtBytes(xip.saved_bytes) });
}

// Card `card` as one fold (operator 2026-11-16): `head` in the summary, `body` below; closed at first, and a redraw
// keeps the state the user left it in.
function memFold(card, head, ...body) {
  const old = card.firstElementChild;
  const open = !!(old && old.tagName && old.tagName.toLowerCase() === 'details' && old.open);
  const fold = h('details', { class: 'mem-fold' }, h('summary', {}, head), ...body);
  fold.open = open;
  card.replaceChildren(fold);
}

// Flash card: image sections and their XIP copy, NVS entries, the partition table.
function renderFlash(f, xip) {
  const card = $('#mem-flash');
  const nvs = f.nvs;
  memFold(card,
    h('div', { class: 'mem-head' },
      h('h2', { text: 'Flash' }),
      h('p', { class: 'mem-figure' }, h('b', { class: 'num', text: fmtBytes(f.chip_bytes) }),
        h('span', { text: pageText('memOnChip') }))),
    h('div', { class: 'mem-split' },
      memFacts([
        [pageText('memText'), fmtBytes(xip.text_bytes)],
        [pageText('memRodata'), fmtBytes(xip.rodata_bytes)],
        [pageText('memTextXip'), memXip(xip.text_in_psram, xip.text_pages, xip.page_bytes)],
        [pageText('memRodataXip'), memXip(xip.rodata_in_psram, xip.rodata_pages, xip.page_bytes)],
        [pageText('memAssetsOut'), memAssetsSaved(xip)]
      ]),
      memFacts([
        [pageText('memNvsUsed'), nvs ? pageText('memOf', { used: nvs.used_entries, total: nvs.total_entries })
          : pageText('memNoData')],
        [pageText('memNvsNamespaces'), nvs ? String(nvs.namespaces) : undefined]
      ])),
    h('p', { class: 'hint', text: pageText('memXipHint') }),
    // a scroll box: at 360-390 px the partition table is wider than the page (focusable, so the keyboard scrolls it)
    h('div', { class: 'mem-scroll', role: 'region', tabindex: '0', 'aria-label': pageText('memPartsCaption') },
      h('table', { class: 'mem-tbl parts' },
        h('caption', { class: 'sr-only', text: pageText('memPartsCaption') }),
        h('thead', {}, h('tr', {},
          h('th', { scope: 'col', text: pageText('memColPartition') }),
          h('th', { scope: 'col', class: 'num', text: pageText('memColUsed') }),
          h('th', { scope: 'col', class: 'num', text: pageText('memColSize') }))),
        h('tbody', {}, (f.partitions || []).map(partRow)))));
}

// Task stacks card (0.2.7): size, memory (internal RAM or PSRAM) and the least free stack since boot per task; a
// stack below the board threshold (stack_low, LITE 4c) is in warn ink and named; without stacks one empty-state line.
function renderStacks(stacks) {
  if (!stacks.length) {
    document.getElementById('mem-stacks').replaceChildren(h('h2', { text: pageText('memStacks') }),
      h('p', { class: 'hint', text: pageText('memStacksNone') }));
    return;
  }
  const rows = stacks.map(t => h('tr', {},
    h('th', { scope: 'row' },
      h('span', { class: 'mem-name mono', translate: 'no', text: t.name }),
      h('span', { class: 'mem-meta', text: !t.running ? pageText('memTaskStopped') : (t.psram ? 'PSRAM' : 'SRAM') })),
    h('td', { class: 'num', text: fmtBytes(t.bytes) }),
    h('td', { class: t.stack_low ? 'num warn-ink' : 'num',
      text: t.running ? fmtBytes(t.min_free) + (t.stack_low ? pageText('memStackLow') : '') : '–' })));
  document.getElementById('mem-stacks').replaceChildren(
    h('h2', { text: pageText('memStacks') }),
    h('table', { class: 'mem-tbl' },
      h('caption', { class: 'sr-only', text: pageText('memStacks') }),
      h('thead', {}, h('tr', {},
        h('th', { scope: 'col', text: pageText('memColTask') }),
        h('th', { scope: 'col', class: 'num', text: pageText('memColSize') }),
        h('th', { scope: 'col', class: 'num', text: pageText('memColMinFree') }))),
      h('tbody', {}, rows)));
}

// Internal RAM of one start step: bytes taken, or the bytes it gave back with a minus sign.
function memStepBytes(n) {
  return n < 0 ? '\u2212' + fmtBytes(-n) : fmtBytes(n);
}

// Boot memory breakdown card (Z-515): internal RAM taken by each start step in the order the steps ended, with the
// free internal RAM and the largest free block after it (LITE 4c, '–' from older firmware); hidden without steps.
// A note names the steps that did not fit the table.
function renderBootSteps(steps, dropped) {
  const card = document.getElementById('mem-boot');
  card.hidden = !steps.length;
  if (!steps.length) return;
  const rows = steps.map(st => h('tr', {},
    h('th', { scope: 'row' },
      h('span', { class: 'mem-name mono', translate: 'no', text: st.name }),
      h('span', { class: 'mem-meta', text: memOwner(st.owner) })),
    h('td', { class: 'num', text: memStepBytes(st.bytes) }),
    h('td', { class: 'num', text: fmtBytes(st.free_after) }),
    h('td', { class: 'num', text: st.largest_after !== undefined ? fmtBytes(st.largest_after) : '–' })));
  const parts = [
    h('p', { class: 'hint', text: pageText('memBootHint') }),
    h('table', { class: 'mem-tbl' },
      h('caption', { class: 'sr-only', text: pageText('memBoot') }),
      h('thead', {}, h('tr', {},
        h('th', { scope: 'col', text: pageText('memColStep') }),
        h('th', { scope: 'col', class: 'num', text: pageText('memColUsed') }),
        h('th', { scope: 'col', class: 'num', text: pageText('memColFreeAfter') }),
        h('th', { scope: 'col', class: 'num', text: pageText('memColLargest') }))),
      h('tbody', {}, rows))];
  if (dropped) parts.push(h('p', { class: 'hint', text: pageText('memBootDropped', { count: dropped }) }));
  memFold(card, h('h2', { id: 'mem-boot-title', text: pageText('memBoot') }), ...parts);
}

// Facts of the LVGL own pool (0.2.14): use, peak, fragmentation and chunks; a chunk problem is named.
function memLvglFacts(l) {
  if (!l) return [];
  let chunks = pageText('memOf', { used: l.chunks, total: l.max_chunks });
  if (l.chunk_failed) chunks += pageText('memChunkFailed');
  else if (l.at_limit) chunks += pageText('memChunkLimit');
  return [
    [pageText('memLvglUsed'), pageText('memOf', { used: fmtBytes(l.used), total: fmtBytes(l.total) })],
    [pageText('memLvglPeak'), fmtBytes(l.peak)],
    [pageText('memLvglFrag'), `${l.frag_pct} %`],
    [pageText('memLvglChunks'), chunks]
  ];
}

// Whole page from one answer; registry problems go to the message line.
function renderMemory(r) {
  const xip = (r.psram && r.psram.xip) || {};
  renderHeap('mem-sram', pageText('memSram'), r.sram);
  const xipFact = xip.bytes ? [[pageText('memXipCopy'), fmtBytes(xip.bytes)]] : [];
  renderHeap('mem-psram', 'PSRAM', r.psram, xipFact.concat(memLvglFacts(r.psram && r.psram.lvgl)));
  renderFlash(r.flash || {}, xip);
  renderStacks(r.stacks || []);
  renderBootSteps(r.boot_steps || [], r.boot_steps_dropped || 0);
  const reg = r.registry || {};
  let note = '';
  // Partly filled registry (dropped / missed / rows_left_out): no note, the blocks are in "Pozostałe" (operator
  // 2026-11-16).
  if (!reg.ready) note = pageText('memRegistryOff');
  setMsg($('#mem-msg'), note, note ? 'err' : '');
}

// Fetches /api/memory and redraws; repeats every STATUS_PERIOD_MS while the page is shown and visible.
async function pollMemory() {
  clearTimeout(memTimer);
  memTimer = null;
  if (activeTab !== 'memory' || document.hidden) return;
  try {
    renderMemory(await api('/api/memory'));
  } catch (e) {
    setMsg($('#mem-msg'),
      pageText('memReadFailed',
        { reason: e.message, sec: STATUS_PERIOD_MS / 1000 }), 'err');
  }
  if (activeTab === 'memory' && !document.hidden) memTimer = setTimeout(pollMemory, STATUS_PERIOD_MS);
}
