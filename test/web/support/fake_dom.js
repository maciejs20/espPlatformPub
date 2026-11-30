// Small fake DOM for the page script tests (test/web/*_test.js): elements with attributes, classes, children,
// events with capture and bubble phases, focus, a native-like <dialog>, and a selector engine for compound selectors
// (tag, #id, .class, [attr], [attr="value"], [attr=value]), comma lists and descendant combinators, and an innerHTML
// setter for well-formed markup (text is kept per element, not interleaved).  Enough for web/js/shell.js and
// web/js/notify_page.js; not a browser.  Used by: node test/web/shell_test.js, node test/web/notify_page_test.js
'use strict';

// One compound selector part ("button.primary[aria-pressed]") as a list of checks.
function parseCompound(text) {
  const checks = [];
  const re = /([a-zA-Z][\w-]*)|#([\w-]+)|\.([\w-]+)|\[([\w-]+)(?:="([^"]*)"|=([\w-]+))?\]/g;
  for (const m of text.matchAll(re)) {
    if (m[1]) checks.push(el => el.tagName === m[1].toUpperCase());
    else if (m[2]) checks.push(el => el.getAttribute('id') === m[2]);
    else if (m[3]) checks.push(el => el.classList.contains(m[3]));
    else if (m[5] !== undefined || m[6] !== undefined) checks.push(el => el.getAttribute(m[4]) === (m[5] ?? m[6]));
    else checks.push(el => el.hasAttribute(m[4]));
  }
  return el => checks.every(c => c(el));
}

// True when `el` matches `selector` (comma list of descendant chains).
function matches(el, selector) {
  return selector.split(',').some(alt => {
    const parts = alt.trim().split(/\s+/).map(parseCompound);
    if (!parts[parts.length - 1](el)) return false;
    let node = el.parentNode;
    for (let i = parts.length - 2; i >= 0; i -= 1) {
      while (node && !(node.tagName && parts[i](node))) node = node.parentNode;
      if (!node) return false;
      node = node.parentNode;
    }
    return true;
  });
}

// Class list over the element's class attribute.
class ClassList {
  // Keeps the owner element.
  constructor(el) { this.el = el; }
  // The class names as an array.
  list() { return (this.el.getAttribute('class') || '').split(/\s+/).filter(Boolean); }
  // True when the class is set.
  contains(c) { return this.list().includes(c); }
  // Adds classes.
  add(...cs) { this.el.setAttribute('class', [...new Set([...this.list(), ...cs])].join(' ')); }
  // Removes classes.
  remove(...cs) { this.el.setAttribute('class', this.list().filter(c => !cs.includes(c)).join(' ')); }
  // Sets or clears a class; returns the new state.
  toggle(c, on) {
    const want = on === undefined ? !this.contains(c) : !!on;
    if (want) this.add(c); else this.remove(c);
    return want;
  }
}

// Elements without a closing tag.
const kVoid = new Set(['input', 'br', 'meta', 'img', 'hr', 'link']);
// The text of HTML-escaped `text`.
function unescape(text) {
  return text.replace(/&(amp|lt|gt|quot|#39);/g, (_, e) => ({ amp: '&', lt: '<', gt: '>', quot: '"', '#39': "'" }[e]));
}

// Parses `html` into children of `root` (the form controls get value, checked and a select its selected value).
function parseInto(root, html) {
  const re = /<\/([a-zA-Z0-9]+)\s*>|<([a-zA-Z0-9]+)((?:\s+[^\s=>/]+(?:="[^"]*")?)*)\s*\/?>|([^<]+)/g;
  let node = root;
  for (const m of html.matchAll(re)) {
    if (m[1]) {
      if (node.tagName === 'SELECT') {
        const chosen = node.children.find(o => o.hasAttribute('selected')) || node.children[0];
        node.value = chosen ? chosen.getAttribute('value') : '';
      }
      node = node.parentNode || root;
    } else if (m[2]) {
      const el = root.ownerDocument.createElement(m[2]);
      for (const a of (m[3] || '').matchAll(/([^\s=>/]+)(?:="([^"]*)")?/g)) el.setAttribute(a[1], unescape(a[2] ?? ''));
      if (el.hasAttribute('value')) el.value = el.getAttribute('value');
      el.checked = el.hasAttribute('checked');
      node.append(el);
      if (!kVoid.has(m[2].toLowerCase())) node = el;
    } else if (m[4]) node.text += unescape(m[4]);
  }
}

// A fake element node.
class Element {
  // A new detached element of `tag` belonging to `doc`.
  constructor(doc, tag) {
    this.ownerDocument = doc;
    this.tagName = tag.toUpperCase();
    this.attrs = new Map();
    this.children = [];
    this.parentNode = null;
    this.listeners = [];
    this.text = '';
    this.classList = new ClassList(this);
    // data-* attributes as camelCase properties, like a browser's dataset
    const attr = k => `data-${String(k).replace(/[A-Z]/g, c => `-${c.toLowerCase()}`)}`;
    this.dataset = new Proxy({}, {
      get: (_t, k) => this.getAttribute(attr(k)) ?? undefined,
      set: (_t, k, v) => { this.setAttribute(attr(k), v); return true; },
    });
    this.style = {};
    this.value = '';
    this.checked = false;
    this.disabled = false;
    this.open = false;
    this.returnValue = '';
  }
  get id() { return this.getAttribute('id') || ''; }
  set id(v) { this.setAttribute('id', v); }
  get className() { return this.getAttribute('class') || ''; }
  set className(v) { this.setAttribute('class', v); }
  get hidden() { return this.hasAttribute('hidden'); }
  set hidden(v) { if (v) this.setAttribute('hidden', ''); else this.removeAttribute('hidden'); }
  get type() { return this.getAttribute('type') || ''; }
  set type(v) { this.setAttribute('type', v); }
  get title() { return this.getAttribute('title') || ''; }
  set title(v) { this.setAttribute('title', v); }
  get href() { return this.getAttribute('href') || ''; }
  get textContent() { return this.text + this.children.map(c => c.textContent).join(''); }
  set textContent(v) {
    this.children.forEach(c => { c.parentNode = null; });
    this.children = [];
    this.text = String(v);
  }
  get firstElementChild() { return this.children[0] || null; }
  get firstChild() { return this.children[0] || null; }
  get name() { return this.getAttribute('name') || ''; }
  // Replaces the children with the parsed markup.
  set innerHTML(html) { this.textContent = ''; parseInto(this, String(html)); }
  // Puts `node` in this element's place.
  replaceWith(node) {
    const parent = this.parentNode;
    if (!parent) return;
    if (node.parentNode) node.remove();
    parent.children[parent.children.indexOf(this)] = node;
    node.parentNode = parent;
    this.parentNode = null;
  }
  // Attribute access.
  getAttribute(n) { return this.attrs.has(n) ? this.attrs.get(n) : null; }
  // Sets an attribute (string value).
  setAttribute(n, v) { this.attrs.set(n, String(v)); }
  // Removes an attribute.
  removeAttribute(n) { this.attrs.delete(n); }
  // True when the attribute is present.
  hasAttribute(n) { return this.attrs.has(n); }
  // Appends nodes or strings (a string becomes a text-only span-less child holder).
  append(...nodes) {
    for (const n of nodes) {
      if (typeof n === 'string') { this.text += n; continue; }
      if (n.parentNode) n.remove();
      n.parentNode = this;
      this.children.push(n);
    }
  }
  // Inserts nodes before the first child.
  prepend(...nodes) {
    const old = this.children;
    this.children = [];
    this.append(...nodes);
    this.children.push(...old);
  }
  // Replaces the children.
  replaceChildren(...nodes) { this.textContent = ''; this.append(...nodes); }
  // Detaches the element from its parent.
  remove() {
    if (!this.parentNode) return;
    this.parentNode.children = this.parentNode.children.filter(c => c !== this);
    this.parentNode = null;
  }
  // True when `sel` matches.
  matches(sel) { return matches(this, sel); }
  // The nearest ancestor-or-self matching `sel`, or null.
  closest(sel) {
    for (let n = this; n && n.tagName; n = n.parentNode) if (matches(n, sel)) return n;
    return null;
  }
  // Every descendant in document order.
  descendants() { return this.children.flatMap(c => [c, ...c.descendants()]); }
  // First matching descendant or null.
  querySelector(sel) { return this.descendants().find(e => matches(e, sel)) || null; }
  // Every matching descendant.
  querySelectorAll(sel) { return this.descendants().filter(e => matches(e, sel)); }
  // Registers a listener; options `capture` and `once` are honoured.
  addEventListener(type, fn, opts) {
    const o = typeof opts === 'boolean' ? { capture: opts } : (opts || {});
    this.listeners.push({ type, fn, capture: !!o.capture, once: !!o.once });
  }
  // Removes a listener.
  removeEventListener(type, fn) { this.listeners = this.listeners.filter(l => l.type !== type || l.fn !== fn); }
  // Dispatches `event` through capture (document down) and bubble (target up); returns !defaultPrevented.
  dispatchEvent(event) {
    const path = [];
    for (let n = this; n; n = n.parentNode) path.push(n);
    path.push(this.ownerDocument);
    event.target = this;
    const call = (node, capture) => {
      for (const l of node.listeners.slice()) {
        if (event.stopped || l.type !== event.type) continue;
        if (node !== this && l.capture !== capture) continue;
        if (l.once) node.removeEventListener(l.type, l.fn);
        event.currentTarget = node;
        l.fn.call(node, event);
      }
    };
    for (let i = path.length - 1; i > 0 && !event.stopped; i -= 1) call(path[i], true);
    if (!event.stopped) call(this, true);
    for (let i = 1; i < path.length && !event.stopped && event.bubbles; i += 1) call(path[i], false);
    return !event.defaultPrevented;
  }
  // A click: toggles a checkbox first (reverted when prevented), like a browser.
  click() {
    const box = this.tagName === 'INPUT' && this.type === 'checkbox';
    if (box) this.checked = !this.checked;
    const ok = this.dispatchEvent(new Event('click', { bubbles: true }));
    if (box && !ok) this.checked = !this.checked;
    if (ok && box) this.dispatchEvent(new Event('change', { bubbles: true }));
    if (ok && this.tagName === 'A' && this.href.startsWith('#')) this.ownerDocument.navigate(this.href);
    return ok;
  }
  // Moves the focus here.
  focus() { this.ownerDocument.activeElement = this; }
  // Moves the focus away to the body, like a browser.
  blur() { if (this.ownerDocument.activeElement === this) this.ownerDocument.activeElement = this.ownerDocument.body; }
  // Opens a dialog modally.
  showModal() { this.open = true; this.ownerDocument.modal = this; }
  // Closes a dialog with an optional return value and fires its close event.
  close(value) {
    if (!this.open) return;
    if (value !== undefined) this.returnValue = value;
    this.open = false;
    if (this.ownerDocument.modal === this) this.ownerDocument.modal = null;
    this.dispatchEvent(new Event('close'));
  }
  // Scrolling does nothing here.
  scrollIntoView() {}
}

// A minimal event.
class Event {
  // Event of `type`; `bubbles` as given.
  constructor(type, opts = {}) {
    this.type = type;
    this.bubbles = !!opts.bubbles;
    this.defaultPrevented = false;
    this.stopped = false;
    Object.assign(this, opts.init || {});
  }
  // Marks the default action as cancelled.
  preventDefault() { this.defaultPrevented = true; }
  // Stops the propagation.
  stopPropagation() { this.stopped = true; }
  // Stops the propagation and the remaining listeners.
  stopImmediatePropagation() { this.stopped = true; }
}

// A fake document with <html>, <head> and <body>, a location hash and a history.
function makeDocument() {
  const doc = {
    listeners: [], readyState: 'complete', activeElement: null, modal: null, parentNode: null,
    addEventListener(type, fn, opts) { Element.prototype.addEventListener.call(this, type, fn, opts); },
    removeEventListener(type, fn) { Element.prototype.removeEventListener.call(this, type, fn); },
    createElement(tag) { return new Element(doc, tag); },
    createElementNS(_ns, tag) { return new Element(doc, tag); },
    querySelector(sel) { return doc.documentElement.closest(sel) || doc.documentElement.querySelector(sel); },
    querySelectorAll(sel) { return doc.documentElement.querySelectorAll(sel); },
    getElementById(id) { return doc.querySelector(`#${id}`); },
  };
  doc.documentElement = new Element(doc, 'html');
  doc.head = new Element(doc, 'head');
  doc.body = new Element(doc, 'body');
  doc.documentElement.append(doc.head, doc.body);
  doc.activeElement = doc.body;
  return doc;
}

module.exports = { makeDocument, Event, Element };
