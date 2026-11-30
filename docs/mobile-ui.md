# Shared mobile web interface

Status: platform part done in espPlatform 0.10.0 (tokens, shell, components, contract section 12, fixture page);
next each product adopts it.
Decisions: op. 2026-11-07 (operator, brainstorming session); notes of the session kept outside the repo.

## 1. Intent

Both ESP32 products built on espPlatform (the panel product and the bridge product) get one shared web interface: the same look,
the same page shell and the same components, delivered by espPlatform. Each product adds only its own pages and
texts.

The main use case is configuring a device from a phone on the sofa. The most frequent task is HomeKit on
the bridge product: show or hide a CLU object in Apple Home and rename it. Today the the bridge product page is desktop only
(`viewport width=1280`, `body min-width 1024px`, fixed 250 px side column), so a phone shows a zoomed-out page
where nothing is readable. The the panel product page already works on a phone (drawer below 960 px) but looks different.

## 2. Goals

- One look for both products, dark by default (based on the current the bridge product palette), light and auto
  modes available (rule `esp32-cpp.md` §Embedded web page: modes auto/light/dark, theme set before first paint).
- Phone first: every page usable at 360–430 px width with one thumb, no horizontal scrolling, no zoom needed.
- Desktop keeps working (checked at 820 and 1280 px).
- Obvious to use: a user who never read docs finds how to hide an object and rename it in seconds.
- The shell, tokens and shared components live in espPlatform; products contain no copy of them (one common
  code rule of both products).

## 3. Non-goals

- No change of the device APIs or settings beyond what a page needs (each route keeps its contract).
- No new features; this is layout, look and interaction.
- The on-board LCD/OLED screens are not part of this.
- The server version of the bridge is not changed by this work.

## 4. Anti-goals (a failure even if it works)

- Hard or non-obvious interaction (operator's words: "trudny i nieoczywisty"): hidden gestures, icons without
  labels, actions only reachable by long-press or swipe, unclear save state.
- Small touch targets (below 44 px on touch), tiny text (below 13 px for running text), desktop layout scaled down.
- Any framework, CDN, web font or external asset (the page must work offline from the device AP).

## 5. Constraints

- Vanilla HTML/CSS/JS, `'use strict'`, gzipped into firmware by `scripts/build/embed_web.py`; report gzip size
  before/after per product; flash and RAM budgets of the smallest product env must still fit.
- Access rules `web-auth.md`: header shows access state and one Log in / Log out button; controls that need a
  session stay visible but disabled with the reason "zaloguj się, aby zmienić"; everyday operations work without a
  session. Shared login of espPlatform 0.9.30 (cookie session) is used as is.
- Accessibility: visible focus, labels on every control, `aria-live` for toasts, `prefers-reduced-motion`,
  contrast recorded in the design record.
- Product names never appear in espPlatform code (`check_platform_clean.py`); product texts come from the product.
- User texts Polish (default language); code, comments and docs English.

## 6. Decided by the operator (op. 2026-11-07)

- Same look for both products (one shared skin, not per-product themes).
- Dark look as base, from the current the bridge product page; light and auto as options (rule above).
- Navigation on a phone: a bottom tab bar with the product's 4 main sections and a fifth tab "Więcej" that lists
  the remaining sections. (Desktop layout: see §7.) A product with the advanced view switch (0.22.0, contract 12.3)
  has it as the last row of that list, and "Więcej" is then shown also without remaining sections. Since 0.35.0 a
  product may group its entries (hook `navGroups`, contract 12.3): the side navigation and the "Więcej" list show the
  ungrouped entries first, then collapsible groups; without the hook both stay as described here.
- HomeKit object list on a phone (the bridge product): search field on top and type filter chips with counts; each row
  shows the name, the object id small below, and a switch "pokaż w Domu" that saves at once and confirms with a
  toast; tapping the row opens a bottom sheet with the name field and the object's other options (colour mode,
  sensor type, invert) with Cancel / Save.
- Skills used for the design: `interface-design` (craft and design record), patterns from `ui-ux-pro-max` as
  reference only (no framework code), audit with `web-design-guidelines` at the end.
- Login bar and busy login (op. 2026-11-11, espPlatform 0.11.0): a product may show one login bar at the bottom of a
  section that holds change controls while there is no session (hook `lockBar`, `refreshLockBar()`: lock icon, title,
  one muted line, "Zaloguj się" opening the login sheet; sticky above the tab bar, hidden by a pending save bar);
  while a login request runs the sheet's login button is disabled with a spinner and "Logowanie…", the password field
  read-only. Contract §12.3, design record `web/design.md`.

## 7. Settled by the supervisor (follow from §6 and the rules; operator may overrule)

- **Ownership:** espPlatform defines the tokens, the base element rules (`button`, `input`, `select`, `a`,
  focus, reduced motion) and all shared components; products stop defining them. This changes `docs/contract.md`
  §12 (web) and is a breaking change for both products: espPlatform 0.10.0 (MINOR, operator rule for MAJOR),
  `test_platform_css.py` and the contract table are rewritten. Products keep only product pages and texts.
- **Shell:** espPlatform ships the page skeleton as components (header with state and login button, tab bar,
  side nav, section switch by URL hash, toast, dialog, bottom sheet) in its CSS/JS; the product's own
  `index.html` uses them and declares its sections in one table (id, label, icon, `tab` or `more`, needs
  session). `embed_web.py` keeps merging platform and product files as today.
- **Size:** shared CSS/JS ship to every product (no per-product split); the builder reports gzip size per
  product and the free app partition of the smallest env (`kc868a8-n4`, LITE, firmware 1 745 698 B in
  the panel product 0.12.0) before and after; a component only one product uses stays in that product's files.
- **Migration:** espPlatform first, then each product in one step (no old and new styles side by side):
  the bridge product first (biggest gain), then the panel product. the panel product's design record `.interface-design/system.md` is
  replaced by a reference to the shared design record in espPlatform (`web/design.md`), which holds the
  dark-default decision dated op. 2026-11-07.
- **Icons:** inline SVG in the shared JS/CSS (not an external asset), drawn from Lucide (ISC licence; until 0.37.2
  Font Awesome Free; licence note in the shared design record), every icon with a visible text label.
- **HomeKit immediate save:** today the bridge product saves the shown objects as one list (`POST /api/objects/access`
  `homekitObjects`) and names in bulk (`POST /api/homekit/devices`). The switch adds one route that changes one
  object (`POST /api/homekit/object` `{id, shown}`, session + CSRF, docs/api.md, route count), so two quick taps
  never overwrite each other; the bottom sheet's Save uses the same route with the name and options. A failed
  save flips the switch back and shows the device's reason in a toast.

## 8. Left to the builder

- Desktop layout from 960 px: side navigation with the same sections as the tab bar (supervisor's call).
- Exact token values (spacing, type scale, radius, colours) derived from the the bridge product palette and the token
  names already required by `docs/contract.md` §12; recorded in the shared design record.
- Which 4 sections each product puts in the tab bar (proposal to the operator per product before building it).
- Final component list beyond §7: section card, list row with switch, search field, filter chips, form field,
  save bar for multi-field forms.
