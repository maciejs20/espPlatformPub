#!/usr/bin/env python3
# Screenshots of a product's web page against the mock API (docs/mobile-ui.md, web/design.md).
#
# For every scenario x width x theme the script opens the page served by web_preview.py, reads the section list
# from the page itself (the shown entries of the defineSections() table of shell.js, contract 12.3) and saves a
# full-page PNG of every section to build/web-shots/<label>/<scenario>-<section>-<width>-<theme>.png.  Below 960 px
# it also photographs the open "Więcej" sheet when the tab bar has one.  --login photographs the logged-in view.
# The PNG files are never committed (build/ is in .gitignore).  An uncaught JavaScript error ("pageerror") on any page
# fails the run: the errors are listed at the end and the exit code is 1.
#
# Needs Playwright for Python and Chromium: pip install playwright; python -m playwright install chromium.  Without a
# downloaded browser it uses an installed Chromium (--chromium or PLAYWRIGHT_CHROMIUM, default
# /opt/pw-browsers/chromium).  Run from the project root (the shared tree alone photographs its fixture product):
#     python3 platform/scripts/web/web_shots.py --label before
#     python3 platform/scripts/web/web_shots.py --label narrow --width 360 --width 375 --width 390 --theme dark
#     python3 platform/scripts/web/web_shots.py --label nohub --scenario ok --off display --strip
# --off <feature> (repeatable) and --strip are passed to the mock server (web_preview.py).
# Exit codes: 0 shots written without page errors, 1 page errors, 2 usage error or no browser.

import argparse
import os
import sys
import threading
import urllib.parse

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import web_preview  # noqa: E402

ROOT = web_preview.ROOT
# Widths of docs/mobile-ui.md (phone, large phone, tablet, desktop) and both themes.
WIDTHS = [360, 390, 820, 1280]
THEMES = ["light", "dark"]
VIEW_HEIGHT = 900
# Time after the network goes idle for the last paint (transitions are 120-200 ms, web/design.md).
SETTLE_MS = 400
FALLBACK_CHROMIUM = "/opt/pw-browsers/chromium"
# Below this width the tab bar replaces the side navigation (platform.css, 960 px).
BAR_MAX_WIDTH = 960
# Page code that lists the ids of the sections on show (shell.js visibleSections()); [] on a page without the shell.
SECTIONS_JS = "() => (typeof visibleSections === 'function' ? visibleSections().map(s => s.id) : [])"
# Uncaught page errors of the run as "<where>: <message>".
PAGE_ERRORS = []


# Scenario names: the directories of the preview fixtures, the base scenario first.
def scenarios(fixtures_dir=web_preview.FIXTURES_DIR):
    names = sorted(d for d in os.listdir(fixtures_dir) if os.path.isdir(os.path.join(fixtures_dir, d)))
    base = web_preview.BASE_SCENARIO
    return ([base] if base in names else []) + [n for n in names if n != base]


# The section ids of a page answer `ids` (list from SECTIONS_JS) kept to the --section filter `wanted` (None = all);
# invalid entries are dropped, the page order stays.
def pick_sections(ids, wanted=None):
    valid = [i for i in ids if isinstance(i, str) and i]
    return [i for i in valid if wanted is None or i in wanted]


# File name (without directory) of one shot.
def shot_name(scenario, section, width, theme):
    return "%s-%s-%d-%s.png" % (scenario, section, width, theme)


# Starts the mock server of `scenario` on a free port in a background thread; returns (server, url).
def start_server(scenario, log_path, off=(), strip=False):
    server = web_preview.make_server(scenario, 0, log_path, off=off, strip=strip)
    threading.Thread(target=server.serve_forever, daemon=True).start()
    return server, "http://127.0.0.1:%d/" % server.server_address[1]


# Launches Chromium: the Playwright download first, then the installed executable; exits 2 when neither starts.
def launch_browser(pw, executable):
    try:
        return pw.chromium.launch()
    except Exception as first:  # noqa: BLE001 - any launch failure falls back to the executable
        path = executable or os.environ.get("PLAYWRIGHT_CHROMIUM") or FALLBACK_CHROMIUM
        try:
            return pw.chromium.launch(executable_path=path)
        except Exception as second:  # noqa: BLE001
            print("[web-shots] no browser: %s / %s: %s" % (str(first).splitlines()[0], path, second))
            sys.exit(2)


# A new browser context of `width` in `theme` (stored before the first paint), logged in through the mock's real
# POST /api/login when `login`; returns a page of it with the page-error listener for `where`.
def new_page(browser, url, width, theme, login, where):
    ctx = browser.new_context(viewport={"width": width, "height": VIEW_HEIGHT}, color_scheme=theme,
                              device_scale_factor=1)
    ctx.add_init_script("try { localStorage.setItem('theme', %r); } catch (e) {}" % theme)
    if login:
        origin = "%s://%s" % urllib.parse.urlsplit(url)[:2]
        ctx.request.post(origin + "/api/login", headers={"X-Requested-With": "fetch"},
                         data={"password": web_preview.MOCK_PASSWORD})
    page = ctx.new_page()
    page.on("pageerror", lambda err: PAGE_ERRORS.append("%s: %s" % (where, err)))
    return page


# Loads `url` (with its hash) in `page` and waits until the requests stop and the last paint is done.
def load(page, url):
    page.goto(url, wait_until="networkidle")
    page.wait_for_timeout(SETTLE_MS)


# Every shot of one scenario, width and theme; returns the number of files written.
def shoot_view(browser, url, out_dir, scenario, width, theme, args):
    where = "%s %d %s" % (scenario, width, theme)
    page = new_page(browser, url, width, theme, args.login, where)
    load(page, url)
    count = 0
    for section in pick_sections(page.evaluate(SECTIONS_JS), args.section):
        load(page, "%s#%s" % (url, section))
        page.screenshot(path=os.path.join(out_dir, shot_name(scenario, section, width, theme)), full_page=True)
        count += 1
    if width < BAR_MAX_WIDTH and page.locator("#shell-bar .bar-more").count():
        page.click("#shell-bar .bar-more")
        page.wait_for_timeout(SETTLE_MS)
        page.screenshot(path=os.path.join(out_dir, shot_name(scenario, "more-sheet", width, theme)))
        count += 1
    page.context.close()
    return count


# Command line: label and optional filters; prints the number of files written.
def main():
    ap = argparse.ArgumentParser(description="Screenshots of the web page against the mock API.")
    ap.add_argument("--label", required=True, help="output directory name in build/web-shots/")
    ap.add_argument("--scenario", action="append", choices=scenarios(), help="default: all")
    ap.add_argument("--section", action="append", help="section id of the page (default: every shown section)")
    ap.add_argument("--width", action="append", type=int, help="default: 360, 390, 820, 1280")
    ap.add_argument("--theme", action="append", choices=THEMES, help="default: both")
    ap.add_argument("--login", action="store_true", help="photograph the logged-in view (mock password)")
    ap.add_argument("--chromium", help="Chromium executable when Playwright has no downloaded browser")
    ap.add_argument("--off", action="append", default=[],
                    choices=sorted(set(web_preview.web_files.FEATURE_FILES.values())),
                    help="board feature the image lacks (passed to web_preview.py, repeatable)")
    ap.add_argument("--strip", action="store_true", help="serve the stripped page files (passed to web_preview.py)")
    args = ap.parse_args()

    from playwright.sync_api import sync_playwright

    out_dir = os.path.join(ROOT, "build", "web-shots", args.label)
    os.makedirs(out_dir, exist_ok=True)
    count = 0
    with sync_playwright() as pw:
        browser = launch_browser(pw, args.chromium)
        for scenario in args.scenario or scenarios():
            server, url = start_server(scenario, os.path.join(out_dir, "requests-%s.log" % scenario), args.off,
                                       args.strip)
            try:
                for width in args.width or WIDTHS:
                    for theme in args.theme or THEMES:
                        count += shoot_view(browser, url, out_dir, scenario, width, theme, args)
            finally:
                server.shutdown()
                server.server_close()
        browser.close()
    print("[web-shots] %d shots in %s" % (count, os.path.relpath(out_dir, ROOT)))
    for line in PAGE_ERRORS:
        print("[web-shots] pageerror %s" % line)
    return 1 if PAGE_ERRORS else 0


if __name__ == "__main__":
    sys.exit(main())
