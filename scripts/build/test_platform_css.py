#!/usr/bin/env python3
# Unit tests of web/platform.css against docs/contract.md, section 12 (stdlib unittest).  Since 0.10.0 the file owns
# the design tokens: every token it reads is defined in it, every colour token is defined for both themes (dark on
# :root, light under :root[data-theme="light"]), the contract table lists exactly the defined tokens, no colour
# literal stands outside the two token blocks, and a product's web/style.css defines none of the shared tokens.
# Run from the root of the product or the tree: python3 <tree>/scripts/build/test_platform_css.py
"""Tests of the shared style sheet."""

import os
import re
import unittest

TREE = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
TOKEN = re.compile(r"--[a-z][a-z0-9-]*")
TOKEN_USE = re.compile(r"var\((--[a-z0-9-]+)")
TOKEN_DEF = re.compile(r"(--[a-z0-9-]+)\s*:\s*([^;]+);")
# A hex or function colour; the ids of the file have letters past a-f or a hyphen.
COLOUR = re.compile(r"(?<![\w-])#[0-9a-fA-F]{3,8}\b(?![\w-])|\b(?:rgba?|hsla?)\(")
DARK_BLOCK = ":root {"
LIGHT_BLOCK = ':root[data-theme="light"] {'
# The two themes of the theme sheet (0.36.0, hook themeSheet): token blocks allowed to hold colour literals.
GRAPHITE_BLOCK = ':root[data-theme="graphite"] {'
INK_BLOCK = ':root[data-theme="ink"] {'
# The third theme of the sheet, Kryształ (0.37.0).
CRYSTAL_BLOCK = ':root[data-theme="crystal"] {'
SHEET_BLOCKS = (GRAPHITE_BLOCK, INK_BLOCK, CRYSTAL_BLOCK)
THEME_BLOCKS = (LIGHT_BLOCK,) + SHEET_BLOCKS
CALM = ':root[data-look="calm"]'
CALM_BLOCK = CALM + " {"
# v0.35.0 values the calm look must not change without the attribute (a product without it), dark then light.
V035_DARK = {"--backdrop": "radial-gradient(circle at 80% 0, #17243a 0, var(--bg) 36%)",
             "--housing-fill": "linear-gradient(145deg, #141d2a, #111923)", "--head-fill": "#101721ed",
             "--fault-fill": "linear-gradient(145deg, var(--fault-wash), var(--bg))",
             "--card-shadow": "0 14px 36px #00000020", "--r-control": "8px", "--r-panel": "14px",
             "--r-dialog": "14px", "--r-chip": "14px"}
V035_LIGHT = {"--backdrop": "var(--bg)", "--housing-fill": "var(--housing)", "--head-fill": "rgba(232, 234, 231, 0.93)",
              "--fault-fill": "linear-gradient(145deg, var(--fault-wash), var(--bg))",
              "--card-shadow": "0 8px 24px -12px rgba(27, 31, 35, 0.18)"}
# Role tokens of 0.36.0 with their defaults = the literal values of v0.35.0.
ROLE_DEFAULTS = {"--fw-label": "750", "--fw-nav": "650", "--fw-brand": "700", "--fw-brand-wide": "760",
                 "--fw-page": "750", "--fw-eyebrow": "800", "--th-case": "uppercase", "--head-blur": "14px",
                 "--r-tag": "999px"}
# Tokens of 0.37.0 with their :root defaults: the switch track follows the accent, no segment or knob shadow.
SHADE_DEFAULTS = {"--switch-on": "var(--signal)", "--seg-lift": "none", "--knob-lift": "none"}
# Colour tokens defined once for both themes: the log console stays dark in both (web/design.md).
SAME_IN_BOTH = re.compile(r"--console")


def read(*parts):
    """Text of a file below the tree."""
    with open(os.path.join(TREE, *parts), encoding="utf-8") as f:
        return f.read()


def uncommented(text):
    """`text` without CSS comments."""
    return re.sub(r"/\*.*?\*/", "", text, flags=re.S)


def block(text, opener):
    """Body of the first rule block of `text` that starts with `opener` (selector and "{"); "" when there is none."""
    start = text.find(opener)
    if start < 0:
        return ""
    return text[start + len(opener):text.index("}", start)]


def definitions(text):
    """Dict token -> value of the declarations in `text`."""
    return {name: value.strip() for name, value in TOKEN_DEF.findall(text)}


def outside_token_blocks(text):
    """`text` without the token blocks of the five themes (dark, light, graphite, ink, crystal)."""
    for opener in (DARK_BLOCK,) + THEME_BLOCKS:
        start = text.find(opener)
        if start >= 0:
            text = text[:start] + text[text.index("}", start) + 1:]
    return text


def contract_tokens(text):
    """Tokens of the table of section 12 of contract text `text`."""
    section = text[text.index("## 12. Page shell and style sheet"):text.index("## 13. ")]
    rows = section[section.index("| Group | Tokens |"):].split("\n")
    table = []
    for row in rows:
        if not row.startswith("|"):
            break
        table.append(row)
    return set(TOKEN.findall("\n".join(table)))


def defined_tokens(css):
    """Every token `css` defines anywhere (token blocks and media query overrides)."""
    return set(definitions(css))


class PlatformCssTests(unittest.TestCase):
    """The file, its two themes and the contract's list."""

    def setUp(self):
        """Fresh uncommented text of the file."""
        self.css = uncommented(read("web", "platform.css"))

    def tearDown(self):
        """Nothing to clean up: the tests only read."""

    def test_every_token_read_is_defined(self):
        """A rule never reads a token the file does not define."""
        self.assertEqual(set(TOKEN_USE.findall(self.css)) - defined_tokens(self.css), set())

    def test_colour_tokens_defined_for_both_themes(self):
        """Each dark token with a colour literal has a light value too (console tokens excepted)."""
        dark = definitions(block(self.css, DARK_BLOCK))
        light = definitions(block(self.css, LIGHT_BLOCK))
        colours = {n for n, v in dark.items() if COLOUR.search(v) and not SAME_IN_BOTH.match(n)}
        self.assertEqual(colours - set(light), set())
        self.assertEqual(set(light) - set(dark), set())

    def test_colour_tokens_defined_for_sheet_themes(self):
        """Graphite, ink (0.36.0) and crystal (0.37.0) each define every dark colour token (console tokens excepted),
        as light does."""
        dark = definitions(block(self.css, DARK_BLOCK))
        colours = {n for n, v in dark.items() if COLOUR.search(v) and not SAME_IN_BOTH.match(n)}
        for opener in SHEET_BLOCKS:
            with self.subTest(block=opener):
                self.assertEqual(colours - set(definitions(block(self.css, opener))), set())

    def test_sheet_theme_blocks_set_colour_scheme(self):
        """Graphite declares color-scheme dark, ink (0.36.0) and crystal (0.37.0) light, so form controls follow."""
        self.assertIn("color-scheme: dark;", block(self.css, GRAPHITE_BLOCK))
        self.assertIn("color-scheme: light;", block(self.css, INK_BLOCK))
        self.assertIn("color-scheme: light;", block(self.css, CRYSTAL_BLOCK))

    def test_crystal_block_values(self):
        """Kryształ (0.37.0): the operator's palette, focus ring #007aff 3 px after a 2 px gap, translucent header
        fill, green switch track, the system face first and the radii 10 / 12 px."""
        crystal = definitions(block(self.css, CRYSTAL_BLOCK))
        want = {"--bg": "#f2f2f7", "--housing": "#ffffff", "--ink": "#000000", "--ink-3": "#636366",
                "--rule": "#c6c6c8", "--well": "#e9e9ee", "--signal": "#0066cc", "--on-signal": "#ffffff",
                "--led-ok": "#248a3d", "--led-warn": "#b25000", "--led-fault": "#d70015", "--switch-on": "#34c759",
                "--head-fill": "rgba(249, 249, 249, 0.8)", "--head-blur": "20px",
                "--focus-ring": "0 0 0 2px var(--housing), 0 0 0 5px #007aff", "--r-control": "10px",
                "--r-panel": "12px", "--seg-lift": "0 1px 3px rgba(0, 0, 0, 0.12)"}
        self.assertEqual({k: crystal.get(k) for k in want}, want)
        self.assertTrue(crystal["--font"].startswith("-apple-system, BlinkMacSystemFont"))

    def test_crystal_solid_header_fallbacks(self):
        """Kryształ's header and tab bar turn solid without backdrop-filter and under reduced transparency."""
        solid = ':root[data-theme="crystal"] { --head-fill: var(--bg); }'
        self.assertIn("@supports not ((backdrop-filter: blur(1px)) or (-webkit-backdrop-filter: blur(1px))) {\n  "
                      + solid, self.css)
        self.assertIn("@media (prefers-reduced-transparency: reduce) {\n  " + solid, self.css)

    def test_sheet_themes_after_calm(self):
        """Each sheet theme block follows the calm block, so its values win over the calm look's."""
        for opener in SHEET_BLOCKS:
            with self.subTest(block=opener):
                self.assertGreater(self.css.index(opener), self.css.index(CALM_BLOCK))

    def test_literal_in_a_sheet_theme_block_is_allowed(self):
        """Literals of the graphite, ink and crystal blocks are not reported; one in a theme rule after them is."""
        sample = (':root[data-theme="graphite"] { --ink: #fff; } :root[data-theme="ink"] { --ink: #000; } '
                  ':root[data-theme="crystal"] { --ink: #111; } :root[data-theme="ink"] a { color: #123456; }')
        self.assertEqual(COLOUR.findall(outside_token_blocks(sample)), ["#123456"])

    def test_contract_lists_exactly_the_defined_tokens(self):
        """Same set both ways: a new token needs its contract line, a stale line goes."""
        self.assertEqual(defined_tokens(self.css), contract_tokens(read("docs", "contract.md")))

    def test_no_colour_literal_outside_token_blocks(self):
        """Colours only in the two token blocks; every rule reads tokens."""
        self.assertEqual(COLOUR.findall(outside_token_blocks(self.css)), [])

    def test_contract_parser_reads_only_the_token_table(self):
        """The table ends at its last row: tokens named in the text after it or in other tables are not listed."""
        sample = ("## 12. Page shell and style sheet: x\n| Class | Parts |\n|---|---|\n| `.card` | `--nope` |\n"
                  "| Group | Tokens |\n|---|---|\n| Text | `--ink`, `--ink-2` |\n\nAfter: `--other`.\n## 13. Next\n")
        self.assertEqual(contract_tokens(sample), {"--ink", "--ink-2"})

    def test_colour_rule_sees_a_literal(self):
        """The pattern finds hex and function colours and leaves ids and tokens alone."""
        self.assertEqual(COLOUR.findall("a { color: #fff; } b { color: rgba(0,0,0,1); }"), ["#fff", "rgba("])
        self.assertEqual(COLOUR.findall("#log-find { color: var(--ink); } #dlg-ok { top: 0; }"), [])

    def test_literal_outside_blocks_is_found(self):
        """A literal in a rule after the token blocks is reported; the blocks' own literals are not."""
        sample = ':root { --ink: #fff; } :root[data-theme="light"] { --ink: #000; } a { color: #123456; }'
        self.assertEqual(COLOUR.findall(outside_token_blocks(sample)), ["#123456"])

    def test_missing_light_value_is_found(self):
        """A dark colour token without a light value shows up in the difference."""
        sample = ':root { --ink: #fff; --s1: 4px; } :root[data-theme="light"] { }'
        dark = definitions(block(sample, DARK_BLOCK))
        light = definitions(block(sample, LIGHT_BLOCK))
        self.assertEqual({n for n, v in dark.items() if COLOUR.search(v)} - set(light), {"--ink"})

    def test_hidden_attribute_rule(self):
        """The base rule [hidden] { display: none !important } is in the file (0.10.1), so a product needs none."""
        self.assertRegex(uncommented(self.css), r"(?m)^\[hidden\]\s*\{\s*display:\s*none\s*!important;\s*\}")

    def test_base_h2_rule(self):
        """Base h2 at body size, weight 650, margin --s2 below (0.10.2, R7: as the product sheets before 0.10.0)."""
        self.assertRegex(self.css, r"(?m)^h2 \{ margin: 0 0 var\(--s2\); font-size: var\(--fs-body\); "
                         r"font-weight: 650; \}")

    def test_button_class_shares_the_button_rule(self):
        """.button (file-picker label, link) takes the base button rule with its height (0.10.2, R8)."""
        rule = block(self.css, "button, .button {")
        self.assertIn("min-height: var(--control-h)", rule)
        self.assertIn("\n.button { margin: 0; font-size: inherit; text-decoration: none; }", self.css)

    def test_savebar_wraps_below_560(self):
        """Below 560 px the save bar wraps: text on its own row, buttons share the next (0.10.2, R9)."""
        self.assertIn("@media (max-width: 559.98px) {\n  .savebar { flex-wrap: wrap; }\n"
                      "  .savebar-text { flex: 1 0 100%; }\n  .savebar button { flex: 1; }\n}", self.css)

    def test_savebar_resting_bar_is_static(self):
        """stickyWhenDirty: a resting bar is static without shadow, sticky only with pending changes (0.10.3)."""
        self.assertIn(".savebar.sticky-dirty:not(.dirty) { position: static; box-shadow: none; }", self.css)

    def test_savebar_help_beside_text(self):
        """The help element sits beside the text lines in the text row, also on the phone (0.10.3), vertically centred
        on them (0.12.0)."""
        self.assertIn(".savebar-text.has-help > :not(span) { grid-column: 2; grid-row: 1 / span 4; "
                      "align-self: center; }", self.css)

    def test_savebar_status_kinds(self):
        """The status line has its ok, warn and err colours from the LED tokens (0.10.3)."""
        self.assertIn(".savebar-status.ok { color: var(--led-ok); }", self.css)
        self.assertIn(".savebar-status.warn { color: var(--led-warn); }", self.css)
        self.assertIn(".savebar-status.err { color: var(--led-fault); }", self.css)

    def test_shell_focused_heading_has_no_ring(self):
        """A heading focused by the shell (data-shell-focus) draws no ring (0.10.2, D16)."""
        self.assertIn("[data-shell-focus]:focus { box-shadow: none; }", self.css)

    def test_view_helper_classes(self):
        """.wide-only shows from 960 px only, .narrow-only below it only (0.10.2)."""
        self.assertIn(".wide-only { display: none !important; }\n@media (min-width: 960px) {\n"
                      "  .wide-only { display: revert !important; }\n  .narrow-only { display: none !important; }\n}",
                      self.css)

    def test_fault_card(self):
        """The fault surface (0.35.0): --fault-fill gradient, --fault-wash border, --fault-ink headings."""
        self.assertIn(".fault-card { border: 1px solid var(--fault-wash); background: var(--fault-fill); }", self.css)
        self.assertIn(".fault-card > h2, .fault-card > h3, .fault-card > .section-heading h2 "
                      "{ color: var(--fault-ink); }", self.css)

    def test_icons_outline(self):
        """Icons are outline (0.38.0): a round 2-unit stroke in currentColor, no fill; no icon rule sets a fill."""
        rule = block(self.css, ".icon {")
        self.assertEqual([line.strip() for line in rule.strip().splitlines()],
                         ["width: 20px;", "height: 20px;", "flex: none;", "fill: none;", "stroke: currentColor;",
                          "stroke-width: 2;", "stroke-linecap: round;", "stroke-linejoin: round;"])
        self.assertEqual(re.findall(r"\.icon[^{]*\{[^}]*\bfill:\s*(?!none)[^;\s][^;]*;", self.css), [])
        self.assertIn(".lockbar > .icon { flex: none; width: 16px; height: 16px; color: var(--led-warn); }", self.css)

    def test_progress_animates_transform(self):
        """The progress fill moves by transform, never by width (0.10.1 audit point)."""
        rule = block(uncommented(self.css), ".progress span {")
        self.assertIn("transition: transform", rule)
        self.assertNotIn("width", rule)

    def test_card_title_band(self):
        """The first h2 or .section-heading of a card sits on a --band band across the full card width (0.12.0), with a
        --rule below and --gap before the content (0.13.1)."""
        css = uncommented(self.css)
        self.assertIn(".card > h2:first-child,\n.card > .section-heading:first-child,\n"
                      ".card > .mem-head:first-child {", css)
        rule = block(css, ".card > .mem-head:first-child {")
        self.assertIn("margin: calc(-1 * var(--pad)) calc(-1 * var(--pad)) var(--gap);", rule)
        self.assertIn("background: var(--band);", rule)
        self.assertIn("border-bottom: 1px solid var(--rule);", rule)
        self.assertIn(".card > h2:first-child, .section-heading h2 { font-size: var(--fs-title); "
                      "font-weight: 650; }", css)

    def test_desktop_header_and_current_link(self):
        """From 960 px the header is 70 px tall on a blurred fill; the current side link has an inset 3 px accent rule
        (0.13.0)."""
        css = uncommented(self.css)
        self.assertIn("@media (min-width: 960px) {\n  :root { --header-h: 70px; }\n}", css)
        head = block(css, "#shell-head {")
        self.assertIn("min-height: var(--header-h);", head)
        self.assertIn("background: var(--head-fill);", head)
        self.assertIn("backdrop-filter: blur(var(--head-blur));", head)
        self.assertIn('#shell-nav .nav-link[aria-current="page"] { background: var(--nav-current); color: var(--ink);\n'
                      "  box-shadow: inset 3px 0 var(--signal); }", css)

    def test_page_head_parts(self):
        """.page-head: eyebrow, h1 at --fs-page from 960 px (--fs-head below), lead line, actions (0.13.0)."""
        css = uncommented(self.css)
        for opener in (".page-head {", ".page-head .eyebrow {", ".page-head .lead {", ".page-head .actions {"):
            self.assertIn(opener, css)
        self.assertIn("font-size: var(--fs-head);", block(css, ".page-head h1 {"))
        self.assertIn("@media (min-width: 960px) { .page-head h1 { font-size: var(--fs-page); } }", css)

    def test_card_surface(self):
        """A card has the gradient fill, the standard rule and the resting shadow (0.13.0)."""
        rule = block(uncommented(self.css), ".card {")
        for part in ("border: 1px solid var(--rule);", "background-image: var(--housing-fill);",
                     "box-shadow: var(--card-shadow);", "border-radius: var(--r-panel);"):
            self.assertIn(part, rule)

    def test_filled_buttons(self):
        """The secondary and the danger button are filled from their tokens (0.13.0)."""
        css = uncommented(self.css)
        self.assertIn("background: var(--button);", block(css, "button, .button {"))
        self.assertIn("button.danger, .button.danger { background: var(--danger); border-color: var(--danger-rule); "
                      "color: var(--danger-ink); }", css)

    def test_calm_page_head_rhythm(self):
        """The calm look puts 32 px (--s6) after the page head, the step before a new topic (0.36.0, rhythm 8/16/32);
        without it the head keeps --gap."""
        css = uncommented(self.css)
        self.assertIn(':root[data-look="calm"] .page-head { margin-bottom: var(--s6); }', css)
        self.assertIn("margin-bottom: var(--gap);", block(css, ".page-head {"))

    def test_table_head_band(self):
        """Every table head cell is on --well with its label at the bottom (0.12.0)."""
        self.assertIn("thead th { background: var(--well); vertical-align: bottom; }", self.css)

    def test_help_card_summary(self):
        """details.help-card: the summary is a title band with a chevron that turns when open, no native marker
        (0.12.0)."""
        css = uncommented(self.css)
        summary = block(css, "details.help-card > summary {")
        self.assertIn("display: flex;", summary)
        self.assertIn("background: var(--band);", summary)
        self.assertIn("font-size: var(--fs-title);", summary)
        self.assertIn("list-style: none;", summary)
        self.assertIn("details.help-card > summary::-webkit-details-marker { display: none; }", css)
        self.assertIn("transform: rotate(-45deg);", block(css, "details.help-card > summary::before {"))
        self.assertIn("details.help-card[open] > summary::before { transform: rotate(45deg); }", css)

    def test_pressed_chip_count_contrast(self):
        """A pressed chip's count inverts the accent (--signal on --on-signal) and outranks a product .count rule
        (0.12.0)."""
        css = uncommented(self.css)
        self.assertIn(".chips button[aria-pressed=\"true\"] .count { background: var(--on-signal); "
                      "color: var(--signal); }", css)
        self.assertNotIn("opacity", block(css, ".chips button .count {"))

    def test_log_dated_rows(self):
        """With a set device clock the log has a 19-character time column; below 560 px the time takes its own line
        (0.12.0)."""
        self.assertIn(".log.dated div { grid-template-columns: 19ch 1ch minmax(0, 1fr); }", self.css)
        self.assertIn("  .log.dated time { grid-column: 1 / -1; }", self.css)

    def test_default_look_keeps_v035_values(self):
        """Without data-look="calm" the dark and light surface, shadow and radius values are those of v0.35.0."""
        dark = definitions(block(self.css, DARK_BLOCK))
        light = definitions(block(self.css, LIGHT_BLOCK))
        self.assertEqual({k: dark.get(k) for k in V035_DARK}, V035_DARK)
        self.assertEqual({k: light.get(k) for k in V035_LIGHT}, V035_LIGHT)

    def test_role_tokens_default_to_v035_literals(self):
        """Every role token of 0.36.0 and --head-blur has its :root default equal to the v0.35.0 literal."""
        dark = definitions(block(self.css, DARK_BLOCK))
        self.assertEqual({k: dark.get(k) for k in ROLE_DEFAULTS}, ROLE_DEFAULTS)

    def test_shade_tokens_keep_the_default_look(self):
        """The 0.37.0 tokens default to the accent and no shadow, so without Kryształ nothing changes."""
        dark = definitions(block(self.css, DARK_BLOCK))
        self.assertEqual({k: dark.get(k) for k in SHADE_DEFAULTS}, SHADE_DEFAULTS)

    def test_every_read_role_token_has_a_root_default(self):
        """A rule that reads a --fw-*, --th-case, --r-tag or --head-blur token finds its default on :root."""
        read_roles = {t for t in TOKEN_USE.findall(self.css)
                      if t.startswith("--fw-") or t in ("--th-case", "--r-tag", "--head-blur")}
        self.assertEqual(read_roles - set(definitions(block(self.css, DARK_BLOCK))), set())

    def test_calm_values_only_under_calm_selector(self):
        """Every selector that names data-look starts with :root[data-look="calm"]."""
        selectors = [sel.strip() for chunk in re.findall(r"([^{};]+)\{", self.css) for sel in chunk.split(",")]
        looks = [sel for sel in selectors if "data-look" in sel]
        self.assertTrue(looks)
        self.assertEqual([sel for sel in looks if not sel.startswith(CALM)], [])

    def test_calm_block_values(self):
        """The calm block: flat surfaces, no resting shadow or blur, weights 550/650, sentence case, radii 4/6 px."""
        calm = definitions(block(self.css, CALM_BLOCK))
        self.assertEqual(calm, {
            "--backdrop": "var(--bg)", "--housing-fill": "var(--housing)", "--fault-fill": "var(--fault-wash)",
            "--card-shadow": "none", "--head-fill": "var(--bg)", "--head-blur": "0px", "--fw-label": "550",
            "--fw-nav": "550", "--fw-brand": "650", "--fw-brand-wide": "650", "--fw-page": "650",
            "--fw-eyebrow": "650", "--th-case": "none", "--r-control": "4px", "--r-panel": "6px",
            "--r-dialog": "6px", "--r-chip": "4px", "--r-tag": "4px"})
        self.assertGreater(self.css.index(CALM_BLOCK), self.css.index(LIGHT_BLOCK))

    def test_log_level_weight_calm_only(self):
        """The log level tag keeps 700 by default and takes --fw-label only in the calm look (0.37.0)."""
        self.assertIn(".log .lv { font-weight: 700; color: var(--console-dim); }", self.css)
        self.assertIn(':root[data-look="calm"] .log .lv { font-weight: var(--fw-label); }', self.css)

    def test_calm_hides_header_title_from_960(self):
        """Calm look: from 960 px the header title is hidden (the page head names the section)."""
        self.assertIn('@media (min-width: 960px) {\n  :root[data-look="calm"] #shell-title { display: none; }', self.css)

    def test_contract_lists_new_tokens(self):
        """The contract table names every token added in 0.36.0 and 0.37.0."""
        self.assertEqual((set(ROLE_DEFAULTS) | set(SHADE_DEFAULTS)) - contract_tokens(read("docs", "contract.md")), set())

    def test_switch_round_in_every_theme(self):
        """Switch track a pill (999px) and knob a circle (50%) under every theme selector; no theme or look rule
        changes either radius (op. 2026-11-21: no rectangular switches)."""
        css = self.css
        self.assertIn("border-radius: 999px;", block(css, 'input[type="checkbox"][role="switch"] {'))
        self.assertIn("border-radius: 50%;", block(css, 'input[type="checkbox"][role="switch"]::before {'))
        for rule, body in re.findall(r"([^{}]+)\{([^{}]*)\}", css):
            if 'role="switch"' in rule and "border-radius" in body:
                with self.subTest(rule=rule.strip()):
                    self.assertNotIn("data-theme", rule)
                    self.assertNotIn("data-look", rule)
                    self.assertRegex(body, r"border-radius: (999px|50%);")

    def test_ink_frames_brush_work(self):
        """Tusz (0.37.0): cards, dialogs, save and lock bars framed by four tapered brush masks in --ink-2, three shape
        sets for cards; the boxes keep no rule of their own."""
        css = self.css
        self.assertIn(':root[data-theme="ink"] :is(.card, dialog, .savebar:not(.sticky-dirty:not(.dirty)), '
                      '.lockbar)::before {', css)
        for variant in ("", ':nth-of-type(3n+2)', ':nth-of-type(3n)'):
            if variant:
                self.assertIn(':root[data-theme="ink"] .card' + variant + '::before {', css)
        for token in ("--brush-h2", "--brush-h3", "--brush-v2", "--brush-v3", "--brush-line", "--brush-box"):
            with self.subTest(token=token):
                self.assertIn(token + ":", block(css, INK_BLOCK))
        self.assertIn(':root[data-theme="ink"] :is(dialog, .savebar, .lockbar) { border-color: transparent; '
                      'background: var(--cover); }', css)

    def test_ink_brush_elements(self):
        """Tusz (0.37.0): brush outline on secondary buttons, brush underline on fields and rows, a stroke over the tab
        bar, a swipe under the current tab and a mark after the page heading."""
        css = self.css
        self.assertIn("border-image: var(--brush-box) 4 / 3px / 1px stretch;", css)
        self.assertIn("background: var(--brush-line) 0 100% / 100% 4px no-repeat, var(--well);", css)
        self.assertIn('background: var(--brush-line) 0 100% / 100% 2px no-repeat;', css)
        self.assertIn('background: var(--brush-line) 0 0 / 100% 4px no-repeat, var(--housing);', css)
        self.assertIn(':root[data-theme="ink"] #shell-bar .nav-link[aria-current="page"]::after {', css)
        self.assertIn(':root[data-theme="ink"] .page-head h1::after {', css)

    def test_ink_degrades_to_plain_rules(self):
        """Tusz (0.37.0): forced colours and print drop the brush work for 1 px CanvasText rules; without mask support
        the frames take --rule."""
        css = self.css
        forced = css[css.index("@media (forced-colors: active), print {"):]
        self.assertIn("border: 1px solid CanvasText; border-image: none;", forced)
        self.assertIn("@supports not ((mask-image: none) or (-webkit-mask-image: none)) {\n"
                      '  :root[data-theme="ink"] :is(.card, dialog, .savebar, .lockbar) { border-color: var(--rule); }',
                      css)

    def test_product_style_sheet_defines_no_shared_token(self):
        """The product above this tree, when it has web/style.css, leaves the shared tokens to this file."""
        product = os.path.join(os.path.dirname(TREE), "web", "style.css")
        if not os.path.isfile(product):
            self.skipTest("no product style sheet above this tree")
        with open(product, encoding="utf-8") as f:
            own = set(definitions(uncommented(f.read())))
        self.assertEqual(own & defined_tokens(self.css), set())


if __name__ == "__main__":
    unittest.main()
