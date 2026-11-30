# Design record of the shared device page

Owner: espPlatform (`web/platform.css`, shared page scripts `web/js/`). Products keep only their pages and texts and
point here instead of keeping their own record. Design: `docs/mobile-ui.md`. Contract: `docs/contract.md` §12.

## Intent

- Who: the owner or installer of the device, on a phone on the sofa or at the wall, sometimes on a laptop during
  commissioning; in the local network or in the device's own access point, without internet.
- Most frequent task: show or hide an object in Apple Home and rename it (HomeKit list of the bridge product).
- Feel: a calm dark control surface; state reads like lamps on a module (quiet when healthy, the fault leads).
- Phone first: every page works at 360-430 px with one thumb; desktop (820, 1280 px) keeps working.
- Constraints: vanilla HTML/CSS/JS, system fonts only, no external asset, every byte gzipped into the firmware.

## Tokens

Dark is the default (on `:root`); light redefines only the colour tokens under `:root[data-theme="light"]`. Auto is
resolved by the page script before the first paint to one of the two `data-theme` values.

| Token | Dark | Light | Why |
|---|---|---|---|
| `--bg` (`--plate` alias) | `#0b1018` | `#e8eae7` | page; dark from the bridge palette, light from the first product's plate |
| `--housing` | `#121a26` | `#f8f9f7` | cards, one step above the page |
| `--cover` | `#172231` | `#ffffff` | floating layers (dialog, sheet, menus) |
| `--well` / `--nav` | `#0b121c` / `#0e151f` | `#eef0ec` / `#f1f2ef` | inset fields; side navigation |
| `--ink` .. `--ink-4` | `#e8edf5` `#c3ccd8` `#93a1b5` `#5e6b7e` | `#1b1f23` `#444d55` `#5f6870` `#9aa1a7` | text levels; ink-4 only for disabled |
| `--rule-soft` / `--rule` / `--rule-strong` | `#1b2636` / `#263346` / `#334258` | ink at 8 / 13 / 26 % | separators, edges, control frames |
| `--signal` / `-hover` / `--on-signal` | `#4d8dff` / `#75a8ff` / `#06101f` | `#1d5fae` / `#174f93` / `#ffffff` | the one accent; dark text on the light blue keeps 6:1 |
| `--led-ok/warn/fault` | `#35d08b` `#f2b84b` `#f16f74` | `#23864a` `#c27a06` `#c0341d` | lamp colours |
| `--ok/warn/fault-ink` | as the lamps | `#1d6f3d` `#855000` `#a82c18` | state text, darker in light for contrast |
| `--ok/warn/fault-wash` | `#173b2b` `#3b301c` `#3a1e27` | lamp at 9-12 % | state backgrounds |
| `--on-fault` | `#1a0b0c` | `#ffffff` | text on a fault-coloured button or toast |
| `--fault-fill` | 145° gradient `--fault-wash` → `--bg` | the same of the light values | fault surface `.fault-card` (0.35.0) |
| `--backdrop` | radial `#17243a` at the top right into `--bg` by 36 % | `--bg` | page backdrop of the bridge line (0.13.0) |
| `--housing-fill` | gradient 145° `#141d2a` to `#111923` | `--housing` | card fill (0.13.0) |
| `--head-fill` | `#101721ed` | `--bg` at 93 % | header under a 14 px blur (0.13.0) |
| `--band` | `--cover` | `--well` | card title band and help card summary, visible on the card fill (0.13.1) |
| `--nav-current` | `#1c2d48` | `--signal-wash` | current side link, with an inset 3 px `--signal` rule (0.13.0) |
| `--button` / `-rule` / `-ink` | `#24344a` / `#354a67` / `#dbe7f7` | `#ffffff` / `--rule-strong` / `--ink` | filled secondary button (0.13.0) |
| `--danger` / `-rule` / `-ink` | `#5c292e` / `#7a3a41` / `#ffced1` | `#fbe9e6` / `#e3a99f` / `--fault-ink` | filled destructive button (0.13.0) |
| `--toast-ok` / `-rule` / `-ink` | `#244d39` / `#3d805f` / `--ink` | `#e3f2e8` / `--led-ok` / `--ok-ink` | success toast (0.13.0) |
| `--card-shadow` | `0 14px 36px` black at 12 % | `0 8px 24px -12px` ink at 18 % | resting card shadow (0.13.0) |
| `--console*` | `#070b11`, ink `#d7dde6`, dim `#8592a3` | same | the log stays a dark terminal in both themes |
| `--focus-ring` | 2 px page gap + 2 px accent | same | visible on every surface, follows the theme |
| `--font` / `--mono` | system stacks | same | no web font (offline, flash size) |
| `--fs-legend/small/body/title/head/display/page` | 12 / 13 / 15 / 18 / 22 / 26 / 30 px | same | ratio ~1.2 from 15 px; 13 px smallest running text, 12 px only uppercase legends |
| `--s1` .. `--s7` | 4 8 12 16 24 32 48 px | same | 4 px scale |
| `--pad` / `--gap` / `--row-pad` | 16 (24 from 760 px) / 16 / 8 px | same | card padding, gap between cards, row padding |
| `--r-control/panel/dialog/chip` | 8 / 14 / 14 / 14 px | same | concentric radii; chip = half its 28 px height |
| `--control-h` | 44 px (34 px under `pointer: fine`) | same | touch targets; compact with a mouse |
| `--bar-h` / `--header-h` | 56 / 52 px (70 px from 960 px) | same | bottom tab bar, header |
| `--safe-b` | `env(safe-area-inset-bottom, 0px)` | same | tab bar above the phone's home indicator |
| `--t-fast` / `--ease` | 120 ms, `cubic-bezier(0.23, 1, 0.32, 1)` | same | short motion; off under `prefers-reduced-motion` |
| `--r-tag` | 999 px | same | a product's status or kind tag (0.36.0); 4 px in the calm look |
| `--head-blur` | 14 px | same | blur under the header fill (0.36.0); 0 in the calm look |
| `--fw-label` / `--fw-nav` | 750 / 650 | same | field label and button; side link (0.36.0); 550 in the calm look |
| `--fw-brand` / `--fw-brand-wide` / `--fw-page` / `--fw-eyebrow` | 700 / 760 / 750 / 800 | same | brand (phone, from 960 px), section title, eyebrow (0.36.0); 650 in the calm look |
| `--th-case` | `uppercase` | same | case of `.mem-tbl` heads and the eyebrow (0.36.0); `none` in the calm look |

Calm look (0.36.0, opt-in by `<html data-look="calm">`): the block `:root[data-look="calm"]` after the light block sets
`--backdrop: var(--bg)`, `--housing-fill: var(--housing)`, `--fault-fill: var(--fault-wash)`, `--card-shadow: none`,
`--head-fill: var(--bg)`, `--head-blur: 0px`, the role weights above, `--th-case: none` and radii 4 / 6 / 6 / 4 px
(`--r-control/panel/dialog/chip`), `--r-tag: 4px`; the lock bar is flat `--cover` with its rule, and from 960 px the
header title is hidden (the page head names the section).
Rhythm of the calm look (0.36.0): 8 px inside a group, 16 px (`--gap`) between blocks, 32 px (`--s6`) after the page
head, before the page's topics; products follow it in their own components.

Faces (0.36.0): `--font-head` (headings, `#shell-title`, the brand) and `--font-figures` (`.num`, memory figures, the
product's figure values) are `var(--font)` by default; a theme may change them.

Themes of the theme sheet (0.36.0, op. 2026-11-21; chosen only where the product passes the hook `themeSheet`):

| Token | Grafit (`graphite`) | Tusz (`ink`) |
|---|---|---|
| `--bg` / `--housing` / `--cover` | `#161513` / `#1d1c19` / `#262420` | `#f2eee4` / `#f2eee4` (= page) / `#faf8f2` |
| `--well` / `--nav` / `--nav-current` | `#121110` / `#191816` / `#26241f` | `#ece8dd` / `#ede9de` / `#e6e3dc` |
| `--backdrop` / `--housing-fill` / `--head-fill` | flat (`--bg` / `--housing` / `--bg`) | flat, the same |
| `--band` | `#23211d` with a dial scale of ticks | `transparent`, a brush stroke under the title |
| `--ink` .. `--ink-4` | `#ece6da` `#c8c0b2` `#9d9586` `#615b51` | `#1d1b18` `#45413a` `#686256` `#a39d90` |
| `--rule-soft` / `--rule` / `--rule-strong` | `#26241f` / `#33302a` / `#6b655a` | ink at 10 / 18 % / `#847d6f` |
| `--signal` / `-hover` / `--on-signal` | ivory `#eadcbe` / `#fff2d6` / `#161513` | indigo `#1f4b7a` / `#173a60` / `#faf8f2` |
| `--led-*` / `--*-ink` | `#7ccb8c` `#e8aa45` `#f07a5c` (ink = lamp) | lamps `#3f7a3c` `#a8740f` `#b8361f`, ink `#2f6230` `#7a5410` `#a42d1a` |
| `--*-wash` | `#1e2b21` `#30281a` `#35211c` | `#e4e6d4` `#ede0c2` `#f1dcd2` |
| `--fault-fill` / `--card-shadow` | `--fault-wash` / none | the same |
| radii control / panel / dialog / chip / tag | 3 / 4 / 6 / 3 / 2 px | 2 px each |
| `--pad` / `--gap` / `--row-pad` | as the base | 20 (28 from 760 px) / 28 / 10 px |
| faces | figures `--mono` | headings: system serif stack |
| `--console` | `#0f0e0c` (warm terminal) | dark as the base |

Every dark colour token has a value in both blocks (no derived token was needed). Decoration: Grafit underlines links,
draws the tick scale on card title bands and lightens headings to 600; Tusz drops card frames
and fills, draws brush strokes (alpha-only SVG masks `--brush-h`, `--brush-v` on a token colour) under card titles, the
header and beside the current side link, brush frames on cards and windows, brush outlines and underlines on
buttons, fields and rows (0.37.0), thick-thin rules (kodomochi-kei) on table heads, and falls back to plain `CanvasText` rules under forced colours and in print.

Theme Kryształ (`crystal`, 0.37.0, op. 2026-11-21): light grouped lists in the idiom of the published Human Interface
Guidelines; no vendor name, logo or brand text anywhere (UI label „Kryształ”).

| Token | Kryształ |
|---|---|
| `--bg` / `--housing` / `--cover` / `--well` / `--nav` | `#f2f2f7` / `#ffffff` / `#ffffff` / `#e9e9ee` (field fill) / `#f2f2f7` |
| `--head-fill` / `--head-blur` | `rgba(249, 249, 249, 0.8)` under `saturate(180%) blur(20px)`; `--bg` without `backdrop-filter` and under `prefers-reduced-transparency` |
| `--nav-current` / `--band` | `#e3e3e8` / `transparent` (title on the card, 0.5 px hairline under it) |
| `--ink` .. `--ink-4` | `#000000` `#3c3c43` `#636366` `#aeaeb2` (the ordered `#6c6c70` is 4.3 on the field fill, which the axe walk found under hints and table heads; `#8a8a8e` would be 3.4 on a card) |
| `--rule-soft` / `--rule` / `--rule-strong` | `#c6c6c8` hairlines (0.5 px) / the same / `#8e8e93` |
| `--signal` / `-hover` / `--on-signal` | `#0066cc` / `#0055aa` / white (white on `#007aff` is 4.0, below 4.5, so buttons take `#0066cc` too) |
| `--led-*` | `#248a3d` `#b25000` `#d70015` (the operator's values; lamps, dots, borders) |
| `--*-ink` | `#1c7533` `#9c4600` `#c00013` (darker than the lamps: `#248a3d` is 4.4 on a card, `#b25000` 4.4 on its wash) |
| `--*-wash` | `#e8f3eb` `#f8ece2` `#fbe7e9` |
| `--button` / `--button-ink` / `--danger-ink` | field fill `#e9e9ee`, no frame / `#0066cc` / `#c00013` |
| `--focus-ring` | 2 px card gap, then 3 px `#007aff` |
| `--switch-on` / `--knob-lift` / `--seg-lift` | `#34c759` (track only) / soft knob shadow / `0 1px 3px rgba(0, 0, 0, 0.12)` (the chosen segment) |
| face / sizes / weights | `-apple-system, BlinkMacSystemFont, "SF Pro Text", "Helvetica Neue", system-ui, sans-serif`; page title 32 px on every width, 700, −0.4 px; card title 17 px 600; body 15 px; small 13 px; labels and nav 500 |
| radii control / panel / dialog / chip / tag | 10 / 12 / 14 / 9 (segment 7) / 6 px |
| `--row-pad` / motion | 11 px / 200 ms `ease` (off under `prefers-reduced-motion`) |

Decoration: cards without frame or shadow, hairline title rule, rows and table cells (the row inset is the card
padding), the large title on the phone too, buttons and fields filled without a frame (a refused field keeps its fault
frame), a chip group as one segmented track with the chosen segment white and raised, translucent header and tab bar
with a hairline, the switch 51 x 31 px with a 27 px white knob. `meta theme-color` follows `--plate` = `#f2f2f7`.

Numbers use `font-variant-numeric: tabular-nums` (`.num`, `time`, `output`).

## Contrast (WCAG ratio, measured 2026-11-07)

Ratio of each ink on page / card / cover / well. Target 4.5 for text; `--ink-4` is for disabled controls only.

| Ink | Dark | Light |
|---|---|---|
| `--ink` | 16.2 / 14.9 / 13.6 / 15.6 | 13.7 / 15.7 / 16.6 / 14.5 |
| `--ink-2` | 11.8 / 10.8 / 9.9 / 11.3 | 7.1 / 8.2 / 8.6 / 7.5 |
| `--ink-3` | 7.3 / 6.7 / 6.1 / 7.0 | 4.7 / 5.4 / 5.7 / 4.9 |
| `--ink-4` (disabled) | 3.5 / 3.2 / 3.0 / 3.4 | 2.2 / 2.5 / 2.6 / 2.3 |
| `--signal` | 6.0 / 5.5 / 5.0 / 5.7 | 5.3 / 6.0 / 6.4 / 5.5 |
| `--ok-ink` | 9.6 / 8.8 / 8.1 / 9.2 | 5.1 / 5.9 / 6.2 / 5.4 |
| `--warn-ink` | 10.7 / 9.8 / 9.0 / 10.2 | 5.5 / 6.3 / 6.7 / 5.8 |
| `--fault-ink` | 6.6 / 6.0 / 5.5 / 6.3 | 5.7 / 6.5 / 6.9 / 6.0 |

Pairs: `--on-signal` on `--signal` 6.0 dark, 6.4 light; `--on-fault` on `--led-fault` 6.6 / 5.6; toast (`--plate` on
`--ink`) 16.2 / 13.7; state ink on its wash (dark) ok 6.2, warn 7.2, fault 5.2 (light washes are translucent over a
card, so the card ratios apply). Console on `--console`: ink 14.4, dim 6.2, err 8.2, warn 10.8, info 9.6.

Component pairs of 0.13.0 (measured 2026-11-12; translucent backgrounds composed over their surface):

| Pair | Dark | Light |
|---|---|---|
| `--button-ink` on `--button` | 10.1 | 16.6 |
| `--danger-ink` on `--danger` | 8.3 | 5.9 |
| toast text (`--toast-ok-ink`) on `--toast-ok` | 8.1 | 5.3 |
| `--fault-ink` on the error toast | 5.2 | 6.0 |
| `--ink` / `--ink-2` on `--nav-current` | 11.8 / 8.5 | 12.8 / 6.6 |
| `--ink-3` legend on `--nav` | 7.0 | 5.0 |
| `--signal-hover` eyebrow on `--bg` | 8.0 | 6.7 |
| `--ink` on `--head-fill` | 15.3 | 13.9 |

Themes Grafit and Tusz (0.36.0): computed 2026-11-21 with the WCAG formula, not measured on screen. Ratio of each ink
on page / card / cover / well / band (Tusz: card and band = page).

| Ink | Grafit | Tusz |
|---|---|---|
| `--ink` | 14.7 / 13.7 / 12.5 / 15.2 / 12.9 | 14.8 / 14.8 / 16.2 / 13.5 / 14.8 |
| `--ink-2` | 10.1 / 9.4 / 8.6 / 10.5 / 8.9 | 8.8 / 8.8 / 9.6 / 8.0 / 8.8 |
| `--ink-3` | 6.1 / 5.7 / 5.2 / 6.4 / 5.4 | 5.2 / 5.2 / 5.7 / 4.8 / 5.2 |
| `--ink-4` (disabled) | 2.7 / 2.5 / 2.3 / 2.8 / 2.4 | 2.3 / 2.3 / 2.5 / 2.1 / 2.3 |
| `--signal` | 13.5 / 12.6 / 11.4 / 13.9 / 11.8 | 7.7 / 7.7 / 8.4 / 7.1 / 7.7 |
| `--ok-ink` | 9.4 / 8.7 / 8.0 / 9.7 / 8.2 | 6.2 / 6.2 / 6.8 / 5.7 / 6.2 |
| `--warn-ink` | 8.9 / 8.3 / 7.6 / 9.2 / 7.9 | 5.8 / 5.8 / 6.4 / 5.3 / 5.8 |
| `--fault-ink` | 6.6 / 6.2 / 5.6 / 6.9 / 5.8 | 6.1 / 6.1 / 6.7 / 5.6 / 6.1 |

Pairs, Grafit: `--on-signal` on `--signal` 13.5; `--on-fault` on `--led-fault` 6.9; ok / warn / fault ink on own wash
7.6 / 7.1 / 5.5; button 11.7; danger 10.3; toast 10.7; `--ink` on `--nav-current` 12.5; `--ink-3` on `--nav` 6.0;
chip count 7.3; field frame `--rule-strong` 3.2 on page, 3.3 on well; focus ring against `--rule-strong` 6.5. Tusz:
`--on-signal` on `--signal` 8.4; `--on-fault` on `--led-fault` 5.9; ok / warn / fault ink on own wash 5.7 / 5.2 / 5.4;
button 16.2; danger 5.6; toast 5.8; `--ink` on `--nav-current` 13.4; `--ink-3` on `--nav` 5.0; chip count 7.3; field
frame 3.5 on page, 3.3 on well; lamps (dots and borders only, never text) 4.5 / 3.5 / 5.1 on page.

Theme Kryształ (0.37.0): computed 2026-11-21 with the WCAG formula, not measured on screen. Ratio on page / card /
cover / well.

| Ink | Kryształ |
|---|---|
| `--ink` | 18.8 / 21.0 / 21.0 / 17.4 |
| `--ink-2` | 9.8 / 10.9 / 10.9 / 9.0 |
| `--ink-3` | 5.4 / 6.0 / 6.0 / 5.0 |
| `--ink-4` (disabled) | 2.0 / 2.2 / 2.2 / 1.8 |
| `--signal` | 5.0 / 5.6 / 5.6 / 4.6 |
| `--ok-ink` / `--warn-ink` / `--fault-ink` | 5.2 / 5.8 / 5.8 / 4.8; 5.7 / 6.4 / 6.4 / 5.3; 5.8 / 6.5 / 6.5 / 5.3 |

Pairs: `--on-signal` on `--signal` 5.6; `--on-fault` on `--led-fault` 5.4; ok / warn / fault ink on own wash 5.1 /
5.5 / 5.4; button (`#0066cc` on the fill) 4.6; danger 5.3; `--ink` / `--ink-2` on `--nav-current` 16.4 / 8.6; `--ink-3`
on `--nav` 4.7; `--ink` on the header fill (over white) 19.9; chip count 6.4; `--rule-strong` 3.3 on a card, 2.9 on
page; focus ring 4.0 on a card, 3.6 on page; lamps 4.4 / 5.2 / 5.4 on a card (non-text, 3:1). Accepted with the
idiom: the off switch track (`--well` on a card, about 1.2) and the unchosen segment carry no frame; the knob's shadow
and position and the raised white segment mark the state.

## Patterns

Base elements (in `platform.css`): buttons secondary by default with `.primary`, `.danger`, `.quiet`; fields full
width at `--control-h` with a 16 px minimum font on phones (no iOS zoom); one focus ring; disabled controls dimmed
with the reason shown by the page; switch = `input[type=checkbox][role=switch]`, 44 x 28 px, hit area 62 x 46 px on
touch.

Breakpoint 960 px: below it the phone layout (checked at 360, 390 and 430 px), from it the desktop layout. States
of every control: default, hover (background `--well` or `--signal-hover` text), focus (`--focus-ring`), active
(pressed, `--signal-wash` on the bar), disabled (`--ink-4`, 0.5 opacity on switches), error (`--led-fault` frame,
`--fault-ink` text).

- Shell (`web/js/shell.js`): the product calls `defineSections([{id, label, icon, place, session, shown}], hooks)`
  once; at most 4 `tab` entries, the rest `more`; each id has a `<section data-section="id">`.  The address hash
  `#id[/extra]` picks the section; the header title follows it and the focus goes to its heading.
- Header `#shell-head`: sticky, `--header-h` 52 px; product brand `<a class="brand">`, section title (18 px, 650),
  access text (13 px, `--ink-3`), one button "Zaloguj się" / "Wyloguj" (one line), theme button (icon, mode as
  text from 960 px, `aria-label` always).  Below 560 px brand and access text are for screen readers only, so the
  title keeps its room at 360 px; the button names the state.  `scroll-padding` keeps focus clear of header and bar.
- Tab bar `#shell-bar` (below 960 px): fixed bottom, `--bar-h` 56 px + `--safe-b`, surface `--housing`; each tab
  an icon (20 px) above a 12 px label, target at least 44 x 44 px; current tab in `--signal`; "Więcej" only when a
  `more` entry is shown, current while one is on show, opens the sheet with the `more` entries as 52 px rows.
- Side navigation `#shell-nav` (from 960 px): `--nav-w` 232 px on `--nav`; `tab` entries, then a legend "Więcej"
  and the `more` entries; rows 40 px, current row on `--signal-wash` with the icon in `--signal`.  No drawer, no
  hamburger.  Content column at most `--content-max` 1040 px.
- Bottom sheet `dialog.sheet`: below 960 px at the bottom, full width, max 90 dvh, scrolling inside, grab handle as
  a cue only; from 960 px a centred 520 px dialog.  `openSheet({title, body, actions, onAction})`; Esc, scrim and a
  visible Close/Cancel close it; focus to the first field and back to the opener; one sheet at a time.
- Session lock: controls inside `.needs-auth` or `[data-needs-auth]` stay enabled; a tap without a session opens the
  login sheet (password only, error inside) and, after a successful login, the same control gets the tap once;
  `.everyday` is never stopped.
- Section card `.card`: `--housing`, 1 px `--rule-soft`, radius 10 px, padding `--pad`, gap `--gap`.
- Card title band (0.12.0): the card's first `h2`, `.section-heading` or `.mem-head` on `--band` across the full
  card width (negative margins = `--pad`), top radius 13 px (card radius less its 1 px edge), 1 px `--rule` below,
  padding 14 px / `--pad`, `--gap` before the content (0.13.1); title `--fs-title` 18 px, weight 650; the memory cards keep 15 px. `.section-heading` =
  title, optional lead line (13 px `--ink-3`), optional actions at the right end, wrapping.
- "Jak to działa" `details.card.help-card` (0.12.0): closed by default, the last block of a page; the summary is the
  title band (at least `--control-h` tall, 18 px 650) with an 8 px chevron drawn by two borders before the text on the
  same line, pointing right when closed and down when open (`--t-fast`); hover turns the text `--signal-hover`;
  open, the band gets the bottom rule and the text follows in `--ink-2`.
- Table head `thead th` (0.12.0): band on `--well`, labels at the bottom of their cells; the memory tables inset
  their first and last column by 8 px so the band does not end at the text.
- List row `.list-row` (not `.row`, which is the button row of dialogs and forms): a full-width button (name 15 px
  550, id line 13 px `--ink-3`, at least 52 px tall) opening a sheet, and a separate `.row-switch` area of 44 x 44 px.
- Search `.search` (`searchField(id, onInput)`): label with the search icon, `type=search` field, "Wyczyść" button
  shown only with text.
- Filter chips `.chips`: `button[aria-pressed]`, 28 px tall (hit area 44 px on touch), count badge `.count`; one
  line scrolling without a visible scrollbar on the phone, wrapped from 960 px; pressed = `--signal` fill. The badge
  (0.12.0) is a pill of 12 px 650 figures: `--ink-2` on `--rule` (7.9 dark, 6.6 light), on a pressed chip `--signal`
  on `--on-signal` (6.0 / 6.4).
- Sub-tabs (0.48.0, first user the page „Powiadomienia”): a `.chips` track with `role=tablist`, each
  `button[role=tab]` with `aria-selected`, `aria-controls` and roving `tabindex`; the chosen tab looks like a pressed
  chip. Arrow keys, Home and End move and activate; the tab is the hash part after the section id
  (`#<section>/<tab>`, `replaceState`, no new history entry); the parts carry `hidden`.
- Form field `.field`: label, control, `.hint`, `.msg.err`; the control names hint and error in
  `aria-describedby` and carries `aria-invalid` on error.
- Save bar `.savebar` (`saveBar({onSave, onCancel})`): sticky above the tab bar (from 960 px at the bottom of the
  view), "Niezapisane zmiany", Cancel / Save, `aria-live=polite`; a successful save toasts "Zapisano". Save reads
  "Zapisz i uruchom ponownie" when the change needs a restart; Cancel only with `onCancel`; an optional help button
  beside the text lines; an optional status line (`.savebar-status`, ok/warn/err colours) kept at rest, the bar then
  a plain line at the end of its section that turns sticky only while changes are pending (`stickyWhenDirty`).
- Login bar `.lockbar` (`#shell-lockbar`, product hook `lockBar`, 0.11.0): one note at the end of `main` while the
  section on show holds a change control and there is no session; sticky above the tab bar like the save bar (from
  960 px at the bottom of the view); panel gradient `--cover` to `--housing`, 1 px `--rule`, radius 14 px
  (`--r-dialog`), an amber 1 px line (`--led-warn` fading out) along the top edge, `--lift`; lock icon in
  `--led-warn`, title `--ink` 15 px 650, text `--ink-3` 13 px, button "Zaloguj się"; below 560 px the button takes
  its own row. A pending save bar hides it.
- Busy button `button.busy` (0.11.0, the login sheet while its request runs): disabled, a 1 em ring spinner before
  the text ("Logowanie…"), `aria-busy`; a busy primary keeps `--signal` at 80 % opacity instead of the disabled look;
  the ring stands still under `prefers-reduced-motion`.
- Log time column (0.12.0): with a set device clock each row shows local `YYYY-MM-DD HH:MM:SS` in a 19-character
  column, left-aligned; below 560 px the time takes its own line above the level letter and the message; without a
  set clock the seconds since start stay, with one 13 px `--ink-3` note above the console.
- Toasts: above the tab bar below 960 px (`--bar-h` + `--safe-b`), bottom right from 960 px; `role=status`, errors
  `role=alert`.

## Decisions

- op. 2026-11-07: one shared skin for both products, dark default, light and auto as options.
- op. 2026-11-16 (0.22.0): an advanced view switch ("Tryb zaawansowany") as the last row of the side navigation and
  of the "Więcej" sheet, parted from the entries by a `--rule-soft` line: label, the product's "?" and the switch at
  the right edge, 52 px high. The mechanism is the platform's, what counts as advanced is each product's own choice
  (`advanced: true` on a section, `data-advanced` on an element); the choice is the browser's and changes nothing on
  the device. Opt-in: a product without the `advancedMode` hook shows no switch and hides nothing.
- op. 2026-11-12 (0.13.1, request R-24): the card title band stays and must be visible, as the bridge product's band
  (operator): `--band` (dark `--cover`, light `--well`, where the white `--cover` showed no band on `--housing`), a
  1 px `--rule` below instead of `--rule-soft`, 14 px vertical padding and `--gap` before the content.
- op. 2026-11-12 (0.13.0, request R-23 of the bridge product, its decision L-243): the shape, density and components
  of the bridge product's service page become the platform's: radii 8 / 14 px, card padding 16 / 24 px, gap 16 px,
  header 70 px from 960 px with a blurred fill, side navigation 250 px with an inset accent rule on the current link,
  content column 1240 px, page head (`.page-head`), filled secondary and destructive buttons, a green success toast.
  Cards get a second shadow, `--card-shadow`, a resting one well below `--lift`: the rule "one shadow, only for
  floating layers" becomes "one shadow for floating layers, one resting shadow for cards". The card title band of
  0.12.0 stays. The light values are new and measured in the table above. The palette and the font stack stay.
- op. 2026-11-07: phone navigation is a bottom tab bar with 4 sections plus "Więcej" for the rest.
- op. 2026-11-07: HomeKit list variant A (search, type chips with counts, row switch "pokaż w Domu" saving at once,
  bottom sheet for name and options).
- 2026-11-07 (supervisor, `docs/mobile-ui.md` §7): espPlatform owns tokens, base rules and shared components;
  products define none (contract §12, 0.10.0); inline SVG icons with visible labels; one-object HomeKit save route.
- 2026-11-07: dark-default inversion of the rule `esp32-cpp.md` §Embedded web page (light base, dark under
  `:root[data-theme="dark"]`): dark values on `:root`, light values under `:root[data-theme="light"]`, following the
  dark-default decision above.
- 2026-11-07: light colours start from the first product's light tokens; the log console stays dark in both themes.
- op. 2026-11-07: one session-lock mode for both products, overriding `web-auth.md` §Interface ("disabled with the
  reason"): change controls stay enabled; a tap without a session opens the login bottom sheet and after a
  successful login runs the action once; cancel or a refused login runs nothing; everyday controls never stop.
- 2026-11-07: without a stored choice the theme is dark (`currentTheme()` default `dark`); the theme button cycles
  dark, light, auto; dark is kept as no stored value.
- 2026-11-07: below 560 px the header drops the brand and the access text visually (measured: at 360 px they
  pushed the title to zero width and the page scrolled sideways); the login button still names the state.
- 2026-11-07: desktop from 960 px is a fixed side navigation of the same table (`docs/mobile-ui.md` §8).
- 2026-11-07 (0.10.1): controls inside a locked area that change nothing (help, show/hide, copy) carry
  `data-no-lock` / `.no-lock`; `.everyday` stays household operation only. The lock also stops focus and keys on
  text fields without a session (Tab and Escape pass).
- 2026-11-07 (0.10.1): a state change answered 401 opens the login sheet and is retried once (`openLogin()`).
- 2026-11-07 (0.10.1): navigation badges (`setBadge`): fault-coloured count after the label, on the icon corner in
  the tab bar, a dot on "Więcej" for a hidden entry; the count is in the link's `aria-label`.
- 2026-11-07 (0.10.1): below 560 px product header content (`.head-extra`) moves to a second header row (checked
  at 360/375/390 px: title, login button and theme button stay on row one).
- 2026-11-07 (0.10.1): the skip link `#content` focuses `main#content` without routing; `[hidden]` always hides
  (base rule); the progress fill moves by `transform: scaleX()`; the chips row fades out at its right edge on the
  phone as a scroll hint.
- op. 2026-11-07 (audit decisions, 0.10.2): from 960 px the side-navigation legend above the non-tab entries is a
  product text (`shellNavRest`, default "Ustawienia i diagnostyka"); the phone keeps "Więcej" (R-17/R3).
- op. 2026-11-07 (0.10.2): the login sheet names why a login is needed in one line (`openLogin(reason)`,
  `data-auth-reason` or a default per control kind); no viewer banner (R5).
- op. 2026-11-07 (0.10.2): distinct login errors: empty password, wrong password, lockout with the time left
  (`Retry-After`), no connection (R6).
- op. 2026-11-07 (0.10.2): the header access word is "Administrator" instead of "Zalogowano"; the 560 px rule stays
  (R13).
- op. 2026-11-07 (0.10.2): one shared save bar for both products (changed fields, restart note, form submit, one
  button word "Zapisz"); below 560 px the text takes a row and the buttons share the next (Z-935, R9).
- op. 2026-11-07 (0.10.3): the save bar's button reads "Zapisz i uruchom ponownie" when the change needs a restart
  (replaces the one-word rule above for that case); Cancel is optional; a help slot in the text row; an optional
  status line kept at rest, sticky only while changes are pending.
- 2026-11-07 (0.10.2, regressions of the 0.10.0 style move, R7/R8): base `h2` 15 px, weight 650, margin `--s2`;
  `.button` draws a link or a file-picker label as a button with the control height (44 px on touch).
- 2026-11-07 (0.10.2): `--shell-head-h` carries the real header height for sticky product elements (P3); a heading
  the shell focuses on a section change draws no ring (D16) and the first route after load moves no focus, so the
  first Tab reaches the skip link (D29).
- 2026-11-07 (0.10.2): the memory page's partition table scrolls inside its box at 360-390 px; an empty task-stack
  card shows one empty-state line; an empty assets checksum is left out of its line (D18, D24).
- op. 2026-11-11 (0.11.0): a product may opt in to the bottom login bar (hook `lockBar`); it is a single sticky
  note per page, not a banner per control, so the 0.10.2 "no viewer banner" (R5) stays for products without the
  hook. The login button shows a spinner and "Logowanie…" while the check runs; the field is read-only meanwhile.
- op. 2026-11-11 (0.12.0, interface review of 2026-11-11): the card title band, the table head band, the "Jak to
  działa" help card and the chip count pill are shared components of `platform.css`; products define no rules of
  their own for them. A product that draws its blocks as its own panes (not `.card`) gets only the table head band,
  the memory table inset and the dated log rows; its look otherwise stays (one shared skin, op. 2026-11-07).
- op. 2026-11-11 (0.12.0): the pressed chip's count was dark on blue at 75 % opacity (barely readable); it becomes an
  inverted pill (`--signal` on `--on-signal`) that a product's own `.count` rule cannot reach.
- op. 2026-11-11 (0.12.0): the save bar's help element is centred on the text lines (help "?" on the line of its
  label). The "?" mechanics and the stat tiles are product code, not shared components: no platform rule for them.
- op. 2026-11-11 (0.12.0): the log shows the local date and time of each entry when the device clock is set, from
  the reply's clock pair, else the seconds since start with a note.
- op. 2026-11-07 (0.10.2): a section may carry a desktop name (`labelWide`, e.g. "Zasoby" from 960 px, both
  products); `.wide-only` / `.narrow-only` show content on one view only.
- 2026-11-20 (0.35.0, opt-in): collapsible navigation groups (hook `navGroups`): a group is a `details.nav-group`
  whose summary is the legend look with the help card chevron; the side navigation shows the ungrouped entries first,
  then the groups, the "Więcej" sheet the same for its entries; the open state lives only for the page's life, the
  group of the section shown on load opens; a badge in a closed group puts a fault dot on the summary. A flag badge
  (`setBadge(id, true)`) is the same pill with „!” for "needs attention" without a count. Without the hook the
  navigation is unchanged (legend `shellNavRest`).
- 2026-11-20 (0.35.0, opt-in): one fault surface for a block that reports a fault: token `--fault-fill` (a 145°
  gradient of `--fault-wash` into `--bg`, the bridge product's fault summary look) and class `.fault-card` (that
  fill, a `--fault-wash` border, headings in `--fault-ink`); existing components keep their look.
- 2026-11-21 (0.36.0, opt-in, op. 2026-11-21): calm look for the bridge (`data-look="calm"` on `<html>`). The operator
  ordered the "AI-made" look removed; for a product with the attribute this reverses parts of R-23 (op. 2026-11-12,
  0.13.0): no card gradient, no resting card shadow, no blurred header, no backdrop glow, and radii 4 / 6 px instead
  of 8 / 14 px; three weights (400 text, 550 labels, nav, buttons, 650 headings), sentence-case table heads, one
  visible title from 960 px. R-24 (visible title band) stays. Without the attribute every value is that of
  0.35.0. New icons `file`, `wave-square`, `bell`, `qrcode` (additive).
- op. 2026-11-21 (0.36.0, opt-in): two more themes, switched like light and dark: dark „Grafit” (`graphite`, warm
  instrument panel, colour only for states) and light „Tusz” (`ink`, Japanese ink on paper). Five modes in a theme
  sheet opened by the header button (icon only), only for a product that passes the hook `themeSheet`; without it
  the button keeps cycling dark → light → auto and nothing else changes. For the bridge product this supersedes R-24
  (visible filled title band) in Tusz: `--band: transparent` with a brush stroke; Grafit keeps a band with scale
  ticks. Additive for both products: `--font-head`, `--font-figures` (neutral defaults) and the transparent
  `:focus-visible` outline that forced colours turn into a ring.
- op. 2026-11-21 (0.37.0, opt-in, requests of the other product): the dialog's OK button never reads a generic
  „OK”: without a label it reads page text `askConfirm` („Potwierdź”), or `askClose` („Zamknij”) without Cancel; in
  the calm look `.log .lv` takes `--fw-label` (700 stays without it); contract 12.3 and 12.6 note that the icon-only
  theme button comes with the hook and that calm weights come from the `--fw-*` tokens.
- op. 2026-11-21 (0.37.0, opt-in): a sixth theme „Kryształ” (`crystal`), inspired by Apple's design language as the
  operator ordered, following the published Human Interface Guidelines idioms and naming no vendor: light grouped
  lists, translucent header and tab bar, green switch track. Only in the theme sheet; three new tokens `--switch-on`,
  `--seg-lift`, `--knob-lift` keep the default look (accent, no shadow), so a product without the sheet is unchanged.
- op. 2026-11-21 (0.37.0, Tusz): frames as ink line work of varying thickness and more brush elements, as the operator
  ordered: cards, dialogs and sheets, the pending save bar and the lock bar get a hand-drawn frame of four filled
  tapered strokes (alpha masks over the edges in `--ink-2`, three shape sets by `:nth-of-type(3n…)`), secondary buttons
  a brush outline (9-slice `border-image` `--brush-box`), fields and list rows a tapered brush underline
  (`--brush-line`), the phone tab bar one long stroke on top, the current tab a short swipe, the page heading a short
  heavy mark. The thick-thin pair stays on table heads only. Forced colours and print draw 1 px `CanvasText` rules,
  no mask support keeps the `--rule` frame; the focus ring (box shadow) stays over the strokes. `--brush-line` and
  `--brush-box` carry the ink colour in the SVG (a background or border image cannot take a token). Not done: the
  ensō mark for empty states (no shared empty-state class).
- op. 2026-11-21 (0.37.0): switches round again ("rectangular switches do not appeal to me"): the track is a pill
  (999 px) and the knob a circle in every theme and look, no longer `--r-chip`; Grafit's square knob is gone. Other
  radii keep their tokens.
- op. 2026-11-21 (0.37.1): the login bar sits at the bottom of the page on a short section too ("the login bar was
  meant to be at the bottom of the page"): `main` is a column at least the viewport height below the header, its
  `::after` spacer grows (zero high on a long page, so a page without the bar keeps its height) and the bar comes
  after it with its `--s4` top margin; on a long section the bar
  stays sticky. The bar takes the width and side gutters of the section content (`--content-max` less `--s4` each
  side) instead of the whole of `main`. Card and heading spacing unchanged (sections carry no vertical margin).
- op. 2026-11-22 (0.38.0): outline icons for every product ("ikony zmień w espPlatform dla wszystkich targetów";
  first ordered for one product as "the left-menu icons are filled, replace them with outline icons"): the solid
  Font Awesome set is replaced by Lucide 0.460.0, the same 18 keys, one stroke path each on a 24 x 24 view box;
  `.icon` draws a round 2-unit stroke in `currentColor` with no fill (1.67 px at 20 px, 1.33 px in the 16 px lock
  bar, 1.17 px in the 14 px search label), so the current-entry colour rule and every size are unchanged. Mapping:
  overview gauge, list list, home house, warning triangle-alert, gear settings, plug plug, chip cpu, memory
  memory-stick, wrench wrench, more ellipsis, search search, close x, sun-moon sun-moon, lock lock, file file,
  wave-square activity, bell bell, qrcode qr-code. No option keeps the solid set.

## Icons

Icons are drawn from Lucide 0.460.0 (package `lucide-static`, https://lucide.dev, ISC licence) as inline SVG in
the shared scripts, never as an external file; every icon has a visible text label. Licence notice: "Icons:
Lucide, ISC License. Copyright (c) for portions of Lucide are held by Cole Bemis 2013-2022 as part of Feather (MIT).
All other copyright (c) for Lucide are held by Lucide Contributors 2022." The full ISC text is in the
comment above `SHELL_ICONS` in `web/js/shell.js`, so it travels with every copy of the icons. Until 0.37.2 the
icons came from Font Awesome Free (CC BY 4.0); none of them is left.
