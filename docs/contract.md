# Contract between espPlatform and a product

For the agent of a product that takes this tree as `platform/`. Each section says what the product supplies; the fixture
product (`fixture/`) is the smallest working example of all of it: `pio run -e fixture-s3-n16r8` compiles and links it.
Figures named "first product" come from the first consumer of this tree; they are examples, never requirements. Version
line: first tag `v0.9.0` (op. 2026-11-01); changes of each version: `CHANGELOG.md`.

## 1. Toolchain and build

- Platform `pioarduino 55.03.38` (Arduino 3.3.8, ESP-IDF 5.5.4), SDK package `esp32-3.3.8-h-panel.10`
  (`maciejs20/idf-sdk-openclu`; since `.3` built with IP forwarding off, so a client of the configuration AP cannot
  reach the station network; since `.4` on esp32s3 `CONFIG_PM_PROFILING`, mbedTLS allocations in PSRAM,
  `CONFIG_SPIRAM_ALLOW_BSS_SEG_EXTERNAL_MEMORY` (`EXT_RAM_BSS_ATTR`) and TCP window / send buffer 11520 / 11488 B;
  `.6` turns heap task tracking off again: with it on, `.4` hung every image and `.5` still deadlocked in the tracking
  lock, so `heap_caps_get_per_task_info` returns no data;
  `.7` raises the idle task stack on both chips from 1024 to 1536 B, 512 B more internal RAM per core; `.8` adds
  802.11r and tickless idle; `.9` Wi-Fi and lwIP allocations in PSRAM on esp32; `.10` PSRAM task stacks, a 1792 B core
  dump stack and PM profiling on esp32, esp32s3 unchanged, section 32), `-std=gnu++2b`.
  On a share with a foreign owner the product adds `safe.directory` for
  `platform/` too: `copy_bins.py` reads the submodule's commit. The tree holds both lines in `platformio_common.ini`; the product reads
  them as `platform = ${platform_common.platform}`, `platform_packages = ${platform_common.platform_packages}` and takes
  no copy.
- `platformio.ini` of the product: `extra_configs` adds `platform/platformio_common.ini`; `lib_extra_dirs` adds
  `$PROJECT_DIR/platform/lib/{core,net,web}` (and `diag` with the TF-Bus receiver, section 20); `-I src` before `-I platform/src`; `extra_scripts` from
  `pre:platform/scripts/build/*.py`; the source filter `+<../platform/src/>` comes from
  `project_config.EXTRA_SRC_FILTER` through `board_features.py`.
- SDK pin (since 0.9.14): `custom_sdk_sha256` of `[platform_common]` is the sha256 of the package in
  `platform_packages`, the one pin of both products. Every firmware env's `extra_scripts` holds
  `pre:platform/scripts/build/verify_sdk.py` before the scripts that generate or compile anything (a product's own
  check of an empty `platform/` may run before it): it stops the build when the installed package came from another URL or the
  URL's archive has another sum (downloaded once; a marker beside the PlatformIO package dir keeps the pass). An env with
  its own package sets its own `custom_sdk_sha256`; a product keeps no copy of the check. `build_sdk.sh` checks the base
  archive against the `; sdk-base-sha256:` line.
- `lib_archive = yes`, as `${platform_common.lib_archive}`. Without it the library's global objects link anyway (a board
  without Wi-Fi then links Wi-Fi).
- A version set records the tree's commit in `platform_commit` and in `target.json` (`copy_bins.py`, `bin_layout.py`); a
  build refuses a set of another commit of the product or the tree.
- Set directory (optional, since 0.15.0): an env's `board.ini` may set `custom_bin_path = <dir>[/<dir>...]`; its sets
  then lie in `bin/<variant>/<custom_bin_path>/<version>/` instead of `bin/<variant>/<env>/<version>/`, e.g. two
  hardware revisions of one board side by side (`<board env>/rev-a`, `<board env>/rev-b`). Plain names only, none a version,
  `current` or `CURRENT.txt`; two envs never share one (an env that inherits it by `extends` sets its own).
  `bin_layout.py` resolves it for every producer and consumer (`copy_bins.py`, `flash_mac.sh`, `flash.py`,
  `check_symbols.py`, `compare_elf.py`, `scan_release.py --all`); an env without it is unchanged.
- Build output retention (since 0.20.0, codingRules 1.25.0 `scripts.md`): after a successful build `copy_bins.py`
  removes old version sets of the env directory (also a `custom_bin_path` one) and prints `[copy-bins] removed <path>`
  per set and a summary. Kept: the 3 newest plain `x.y.z` versions (numeric order, `bin_layout.KEEP_VERSIONS`), the one
  `current` points to and every version listed in the optional `keep.txt` of the env directory (versions known to run
  on a device, one per line, `#` comments, kept by hand). Other entries (`current`, `CURRENT.txt`, `keep.txt`, suffixed
  versions such as `0.6.0-rc1`, test dirs) are never touched; a dirty build records `-dirty` only in its `commit` file.
  A failed removal is a warning, never a build failure. `PLATFORM_BIN_KEEP_ALL=1` in the build environment skips it.
- ELF archive (since 0.55.0): `copy_bins.py` also copies the set's `firmware.elf` and `commit` to
  `bin/elf/<the set's path below bin/>/` (`bin_layout.archive_elf`), e.g. `bin/elf/full/<env>/<version>/`; the retention
  never removes it, so a core dump of any built version can be decoded. A version rebuilt from another commit keeps
  the first ELF (warning `[copy-bins] warning: … kept`); a missing ELF or a failed copy is a warning, never a build
  failure.
- Flash set (since 0.26.0, codingRules 1.27.0 `esp32-cpp.md` §Flash set): every version set `copy_bins.py` publishes
  is complete for a USB write and the build fails otherwise (`flash_set.check_set`: `flash_args` parses, every listed
  image exists and is not empty, `upload.sh` is executable). Content: the images, `partitions.csv`, `target.json`,
  `commit`, `platform_commit`, `flash_args`, `upload.sh`, `FLASH_USB.txt` (the board note first, the assets paragraph
  only for a board with assets, no product version numbers), `firmware.elf`. `flash_args` grammar (one parser,
  `flash_lib.parse_flash_set`): an optional first line of only write options from `--flash_mode/--flash-mode`,
  `--flash_freq/--flash-freq`, `--flash_size/--flash-size`, each once with one value `[A-Za-z0-9]+`; the build writes
  the flash mode, frequency and size pioarduino uses for the image headers and `pio upload` (ESP32-S3 16 MB QIO-OPI
  envs: `--flash_mode dio --flash_freq 80m --flash_size 16MB`); then `0x<hex> <relative path>` lines (sub-directories
  allowed, no absolute path, no `..`, no `\`). Usable as `esptool ... write_flash -z @flash_args` from the set
  directory. `upload.sh` (POSIX sh, mode 0755, generated per set): `upload.sh --port <dev> [--baud <rate>]` (default
  921600) from any directory runs `python3 -u <relative path>/flash.py --dir <set> --port <dev> --baud <rate>` (no
  absolute or operator path in the set); exit 0 written and verified, 1 refusal or esptool failure, 2 usage error,
  python3 or `flash.py` missing, no `--port`, port path missing, esptool not found. esptool output goes to stdout
  unchanged, the `Błąd:` lines too. esptool lookup of `flash.py`: `<core>/penv/bin/esptool` (core =
  `PLATFORMIO_CORE_DIR`, else `~/pio-build/<PIO_PRODUCT>/core`), then `esptool`, `esptool.py` on PATH, then
  `/opt/homebrew/bin/esptool`; never `~/.platformio`. An erased board (no partition table) is written without
  `--erase-all`. Board check (since 0.30.0): `flash.py` reads the device otadata (8 KB) to find the app
  partition the device boots (the higher valid ESP-IDF `esp_ota_select_entry_t` sequence, slot `(seq - 1) %` number
  of OTA apps; no valid entry = factory, else ota_0), reads the first 4096 B of it and prints one path line naming the
  slot: `płytka (<label>): znacznik w pierwszych 4096 B obrazu na urządzeniu`, `płytka (<label>): brak obrazu
  aplikacji na urządzeniu – nie ma czego porównać` (no 0xE9 image header: nothing compared) or `płytka (<label>): brak
  znacznika w pierwszych 4096 B (starsze firmware) – czytam cały obraz`, the last for an image built before 0.30.0,
  which is then read once up to the length of the set's `firmware.bin`.
  Consumers (products, their docs, the operator) may rely on this content and these exit codes.
- Firmware marker placement (since 0.30.0): `build_info::kFirmwareMarker` lies in section `.rodata_custom_desc`, which
  the SDK linker script places right after `esp_app_desc`, so the marker starts at image offset 0x120 (or after a
  third-party descriptor sharing the section, by link order); content and format are unchanged. `copy_bins.py` fails
  the build when the marker is missing or does not end within the first 4096 bytes of `firmware.bin`
  (`flash_lib.MARKER_HEAD_BYTES`) and prints `[copy-bins] firmware marker at 0x<offset> (USB board check reads 4096
  B)` otherwise. A product must not put its own data into `.rodata_custom_desc` ahead of the marker.
- No operator environment in sources or images (since 0.9.21, op. 2026-11-02): `check_targets.py` rejects in the
  product's and the tree's `src/`, `lib/` (third-party code left out) and `web/` an `#include` of `app/secrets.h`, a
  private IPv4 literal (RFC 1918, except the configuration AP subnet and range texts with a prefix length) and a home
  network host name (`.lan.` label, `.lan` / `.local` suffix; DNS-SD service names allowed); exceptions of the tree's
  files in its `_ENV_LITERAL_ALLOWED`, exceptions of the product's files (since 0.57.0, opt-in) in the optional
  `ENV_LITERAL_ALLOWED` of the product's `project_config.py` (section 11). Before a release the product runs
  `python3 platform/scripts/build/scan_release.py --all bin`
  (or named version dirs): it scans `firmware.bin` and `assets.bin` (since 0.9.24 `firmware.elf` only with `--elf`: the ELF is not part of a
  public release, op. 2026-11-05) for the same
  patterns, every value of the local deny-list (`--denylist <file>` or `ESP_RELEASE_DENYLIST`, else
  `esp-release-denylist.txt` beside the product's repository directory, kept outside every repository;
  missing = exit 2), the
  `#define` strings of the gitignored `src/app/secrets.h` and the build machine's host and user name; since 0.9.24 an
  optional committed `release_scan_allow.txt` in the product root lists literals the image must keep (one per line, `#`
  at the line start = comment): a listed value inside such a literal at the end of a string is not a finding; since
  0.57.0 the optional `RELEASE_PATTERN_ALLOWED` of the product's `project_config.py` (section 11) exempts pattern
  findings; 0 findings is the release condition. Log `/tmp/<product dir>-scan-release.log`.
- Neutral source paths (since 0.9.23): every firmware env's `extra_scripts` holds
  `pre:platform/scripts/build/prefix_map.py`; it maps the project, build workspace and PlatformIO core dirs (taken
  from the env at build time) with `-ffile-prefix-map` and `-fmacro-prefix-map` for every compile unit, so no
  absolute build path reaches the image. Prebuilt SDK archives keep their own paths. Not in the native test env.
- Build environment (since 0.17.1, op. 2026-11-15: every build independent of the IDE): `scripts/lib/pio_env.sh`,
  sourced by bash build scripts, gives each product its own PlatformIO under `$HOME/pio-build/<product>`: core
  `<home>/core` (`PLATFORMIO_CORE_DIR`; an explicit caller value wins), a venv `<home>/penv` with the pinned pio,
  created on first use, and the lock `take_lock` (busy = exit 2); `PIO_WORKSPACE=1` also sets
  `PLATFORMIO_WORKSPACE_DIR=<home>/workspace`. The product sets `PIO_PRODUCT` before sourcing (missing = exit 2) and
  names it in `project_config.PIO_PRODUCT` (§11), which `build_all.sh` and `scripts/test/coverage.sh` read when the
  caller sets none. The product's own build and test scripts source the helper (a product with an
  own copy of such a helper replaces it at its next platform bump). `~/.platformio` stays the IDE's. The first run
  downloads the packages (several GB) into `<home>/core`.
- Build tiers (since 0.61.0): an env of a product's `board.ini` may carry `custom_build_tier = 1|2|3` (own or
  inherited through `extends`; no key = tier 1). `build_all.sh --tier N` builds only the envs with tier <= N and prints
  `SKIP <env> tier <t> > <N>` for each other one; without `--tier` every env builds. A value other than 1, 2, 3 in the
  key stops the script with exit 2 and names the env. `build_all.sh --list` (also with `--tier`) prints the selection
  and exits 0 without building.
- Wi-Fi link gate (since 0.37.2): after each env's build `build_all.sh` runs `scripts/build/check_wifi_link.py <env>
  <firmware.elf>`; an env whose board has the feature `wifi` off fails when the image's symbol table holds `WiFi` or
  `esp_wifi_init` (the Wi-Fi driver, about 400 KB). Files every board builds keep every Wi-Fi call under
  `if constexpr (board::kFeatures.wifi)`.
- `lib_deps` rule: the library finder follows headers only inside `src/` and `include/`, not `-I` paths. Every library
  reached only through a header of `platform/src` must be named: `${platform_common.lib_deps}` holds the shared ones;
  the product adds `board_spec` (its library with `board_types.h`) and, with the settings outside `src/`,
  `settings_model` and `core_crash_parts`. A new include in a platform header adds its library there.

## 2. Lists: `src/app/platform_lists.h` (X-macros, whole lists)

A whole list per product, never a base plus additions: numbers go to RTC memory and logs. A new entry goes at the end.

| Macro | Columns | Required entries |
|---|---|---|
| `PLATFORM_TASKS(X)` | enumerator, name, priority | `App` first; `Net`, `Log`, `Portal` (at most `kMaxTasks` = 10) |
| `PLATFORM_STAGES(X)` | enumerator, name | `Idle` first; `Setup`, `Wifi`, `NetPortal`, `Services` (since 0.9.29) |
| `PLATFORM_RESTART_REASONS(X)` | enumerator, name, `crash_escalation::Restart` class | `None` first; `User`, `Ota`, `OtaRollback`, `HeapLow`, `NetUplink` |
| `PLATFORM_SOCKET_SERVICES(X)` | enumerator, API id, planned maximum | `Http`, `Portal`; optional `TelnetShell`, `ModbusTcp` (see 7) |
| `PLATFORM_KNOWN_STACKS(X)` | name, stack bytes, built | none; the memory page's stack list |

`RestartReason` also has `CrashRetry` (name `crash_retry`, class `Other`, since 0.10.5), `WifiLost` (name
`wifi_lost`, class `Other`, since 0.18.0, section 17) and `WifiSetup` (name `wifi_setup`, class `User`, since 0.31.0:
the Wi-Fi setup wizard stored the network, section 26), added after the product list by this tree
(`PLATFORM_OWN_RESTART_REASONS` in `core/supervisor_lists.h`): a product does not list them and must not use those
enumerators in its own list.

`Services` is the stage the app loop marks while it starts plugins and the product's own services after setup (a
hang there is reported as `services`, not as `setup`); the shared code only requires it.

`core/supervisor_lists.h` stops the build by `static_assert` when a required entry of the first three is missing. The
first three lists are padded in `state.h`, so the RTC layout differs per product: see 6.

Crash parts: a library named `core_crash_parts` with `crash_parts.h`: `CRASH_PARTS_SUBSYSTEMS(X)` (enumerator, API name;
must name `Web`, `Net`, `Boot`, `Unknown`; at most 8; a new entry at the end), `CRASH_PARTS_TASKS(X)` (task name,
subsystem), `CRASH_PARTS_OPTIONAL(X)` (at least one), `CRASH_PARTS_SAFE_MODE(X)` and `CRASH_PARTS_FAULT_RESTARTS(X)` (may
be empty), `CRASH_PARTS_MINIMAL_ROUTES(X)` (at least one; exact route strings of the product).

## 3. Product headers, replaced by name

The platform includes these; the product supplies each under this exact name. `check_platform_clean.py` allows no other
upward include.

| Header | Holds |
|---|---|
| `app/app_config.h` | `namespace cfg`: every tuning constant of section 8 |
| `app/platform_lists.h` | section 2 |
| `bsp/board.h` | `board::kSpec`, `kVariant`, `kFeatures`, `kLimits`, `kPlacement`, `kNetOffer`, `kUart0Tx`, `kUart0Rx`, `kConsole` |
| `bsp/bsp.h` | `bsp::status()` with `.rtc_time_set`, `bsp::rtc_store_now()` |
| `core/board_status.h` | `board_status::partition_usable(const esp_partition_t *)` |
| `core/config_store.h` | section 5 |
| `net/product_state.h` | section 7 |
| `net/product_status.h` | `struct net::ProductStatus`: fields in the `net::Status` snapshot, plain types |
| `net/product_net.h` | `net::kWifiModeUnused` (`wifi_mode_t`), `net::kApSecretBytes`, `net::ap_secret(const settings::Settings &)`, `net::admin_set(const settings::Settings &)` (since 0.9.16: false keeps the `fallback` AP on, see `net_uplink::Input::admin_set`; return true for the plain fallback rules), `const char *net::portal_discovery_host(const settings::Settings &)` (inline; since 0.9.18, was `kPortalDiscoveryHost` in 0.9.17; section 7.1), `const char *net::portal_description()` (inline; since 0.9.31, section 7.2) |
| `web/ota_product.h`, `web/memory_product.h`, `web/routes_product.h` | section 4 |
| `web/ws_product.h` (optional, since 0.9.7) | section 16; without it the status push is off |
| `notify/notify_product.h` (optional, since 0.42.0) | section 31; without it `src/notify/` and the notifier routes are not compiled; since 0.43.0 it also defines `kHttpsChannels` |
| `notify/notify_https_product.h` (optional, since 0.43.0) | section 31, HTTPS channels: present exactly when `kHttpsChannels` is true |
| `core/product_switch_product.h` (since 0.9.13) | section 19 |
| `settings_model.h` | section 5 |
| `board_types.h`, `board_check.h` | section 9 |
| `crash_parts.h` | section 2 |

Generated by the scripts: `gen/build_info_gen.h`, `gen/web_assets_gen.h`.

## 4. Hooks

Link-time, defined by the product (`web/hooks.h`, `web/routes.h`, httpd task); a missing one is a link error:

```cpp
void web::upload_progress(int percent);
void web::upload_finished(bool ok);
void web::upload_inhibit_sleep(bool on);
void web::memory_extra_pool(JsonReply &r);
void web::memory_extra_objects(JsonDocument &doc);
void web::register_all_routes(httpd_handle_t server); // the product's order, register_assets() last
web_session::HashBackend web::auth_backend();         // web/auth.h, section 4.1: the store of the admin hash,
                                                      // called once at the first request (since 0.9.30)
void web::auth_extra(JsonDocument &doc);              // web/auth.h, section 4.1: extra GET /api/auth fields
void web::auth_password_known(std::string_view pw);   // web/auth.h, section 4.1: the proven password (since 0.24.0)
bool web::auth_unreadable_opens_setup();              // web/auth.h, section 4.1: optional, weak default false
                                                      // (since 0.33.0)
bool web::host_allowed_extra(const char *host);       // web/http_server.h, section 4.1: optional, weak default
                                                      // false; true = the DNS-rebinding guard serves this Host
                                                      // (since 0.56.0)
```

Adopting 0.56.0: no product change is needed; without `host_allowed_extra()` only the device's own names pass the
DNS-rebinding guard. A product that defines it (for example from a setting of extra host names) gets those names served
like its own; a Refuse or Redirect becomes Allow (`captive::allow_extra_host`), the `/health` exemption is unchanged.

Adopting 0.33.0: no product change is needed; without `auth_unreadable_opens_setup()` the weak default keeps the
fail-closed 503 of an unreadable stored hash. A product that defines it returning true gets "unreadable counts as not
set": one error line `admin password unreadable - setup opens`, setup opens and writes a fresh hash over the value.

Migration note (0.9.30): since 0.9.30 a product defines `auth_backend()` and `auth_extra()` and deletes its own login
functions; `require_auth`, `require_same_origin` and `allow_read` are defined by the shared `web/auth.cpp`, and the
product calls `web::register_auth()` in `register_all_routes()` and adds `web::kAuthRoutes` to its route count.

Migration note (0.24.0): every product defines `web::auth_password_known(std::string_view)`; one that derives nothing
from the password defines it empty (the fixture does). Without it the link fails.

`web/http_server.h` also declares `screen_idle_step()` and `status_cache_step()`: they are defined by a product that has
those routes and need no definition otherwise, as nothing in the shared code calls them.

Inline in the product's headers (`web/ota_product.h`, `web/memory_product.h`):

```cpp
void web::ota_hook_chunk(const std::uint8_t *data, std::size_t len, std::size_t offset); // beside the marker reader; offset 0 = new image
bool web::ota_hook_accept(httpd_req_t *req, fwmarker::Verdict verdict, esp_err_t &result); // after the board check, before finish; false = refusal sent, send result in `result`
inline constexpr web::OtaTexts web::kOtaTexts{};  // required: refusal texts of POST /api/ota (web/ota_texts.h);
                                                  // a field left out keeps its neutral English text
std::uint32_t web::memory_moved_rodata_bytes();
bool web::memory_fill_partition(JsonObject o, const char *label);
void web::memory_extra_flash(JsonReply &r);
```

`web/routes_product.h`: `web::kRouteCount` (compared with the registrations at start, and `kRouteCount + kHttpUriSpare <=
kHttpMaxUriHandlers` by `static_assert`), and the declarations of the product's `register_*()`.

Supervisor: `esp_err_t supervisor::register_phase_handler()` runs before logging, writes no log, returns the result;
`early_init()` reports it; a repeat call is no error. A product whose own handler must run earlier calls it itself.

### 4.1 Shared login (since 0.9.30)

`web/auth.h` (`src/web/auth.cpp`, logic in `lib/web/web_session`) implements `web-auth.md` for every product; a product
supplies only `auth_backend()` (a `web_session::HashBackend`: read and write of the stored PBKDF2 hash, NVS on the
device) and `auth_extra(doc)` (extra fields of `GET /api/auth`, may add none). httpd task unless noted.

- Routes (`register_auth()`, `kAuthRoutes` 5): `GET /api/auth` → `{"passwordSet", "loggedIn", ...auth_extra}`;
  `POST /api/setup {"password"}` only while no password is set (else 409), logs in; `POST /api/login {"password"}`;
  `POST /api/logout`; `POST /api/password {"current", "password"}` with a session, ends every session and starts a new
  one (a wrong current password is 400, field `current`). Password rule: 8+ characters, a digit, a special character
  (400, field `password`). PBKDF2-HMAC-SHA256, 10 000 iterations, 16-byte salt, always under the watchdog guard
  `http_auth`.
- Access levels (`web_session::Access`): Public (`/health*`, page files, `GET /api/auth`), Setup (`POST /api/setup`),
  OpenRead (every other `/api/` GET), Everyday (household operation: no session, CSRF), Session (every other change).
- Setup gate: the route trampoline runs, after `host_guard`, `setup_gate()`: an OpenRead-level `/api/` route answers
  401 `{"error": "najpierw ustaw hasło administratora"}` before the first password and 503 `zapisane hasło jest
  nieczytelne, spróbuj ponownie` while the store cannot be read; the handler is not called. A product whose
  `auth_unreadable_opens_setup()` returns true (since 0.33.0) never gets the 503: an unreadable value counts as no
  password, so the 401 and setup apply, and the first good setup writes over it.
- Cookie `panelSession` (`Path=/; Max-Age=345600; HttpOnly; SameSite=Strict`); sessions live in RAM with a signing key
  drawn per boot, so they end on restart.
- Lockout: 5 failed logins lock that source IPv4 for 300 s (429 `za dużo prób, spróbuj za kilka minut`), logged once
  per lockout; 8 sources remembered; a new source takes a free or unlocked slot from zero, a locked slot is never taken
  over, and while all 8 are locked every other source counts in one shared overflow slot (same 5 failures, same
  lockout; since 0.10.5).
- CSRF of every state change: `X-Requested-With: fetch`, plus `Origin` naming the Host and `Sec-Fetch-Site`
  same-origin or none when present; a header cut short fails. Refusal 403 `zapytanie z innej strony odrzucone`.
- Checks for handlers: `require_auth(req)` (session + CSRF, first in every state change), `require_everyday(req)`
  (CSRF only, the product lists these routes in its API docs), `require_session_read(req)` (a GET behind the login,
  session without CSRF, e.g. `GET /api/coredump`), `has_session(req)`, `allow_read(req)` (the read gate of
  `GET /api/logs`, `/api/memory`, `/api/memory/heap` and the `/api/ws` handshake: true once a password is set; the
  handler answers 401 `web::kReadRefusedText` or closes the WebSocket with 1008), `require_same_origin(req)` (CSRF
  alone, kept for compatibility: use `require_everyday`). `false` = the refusal is sent (body dropped), the handler
  returns. Refusals: 401 `wymagane logowanie` without a session, 401 before setup, 403 cross-site, 503 store unreadable.
- Refusal log: one throttle per kind (forbidden, setup required, login required), line `auth: <kind> <uri> (n)` at most
  once a minute while refusals repeat.
- `auth_counters()` (any task): `refused` (every refusal this module sent), `failed` (wrong password at login or
  password change), `locked` (429 answers).
- `auth_password_known(password)` (product hook, since 0.24.0): the shared login hands the product the password in
  clear text right after it proved right or was stored: a successful `POST /api/setup`, `POST /api/login` and
  `POST /api/password` (the new password), never a backup restore (`replace_password_hash`) or a refused request. It
  runs in the handler, under the `http_auth` watchdog guard, before the reply; it may take a hash of a few hundred ms.
  The product must not keep, log or send the text; a key derived from it (e.g. the configuration AP key, with
  `net::ap_ssid()`, section 7) is the product's to store. May do nothing.
- Configuration AP key after a password store (since 0.31.0, D-18 amended op. 2026-11-20): when the stored key of a
  running configuration AP changes, the net task restarts the AP at once (a password change: it never stays keyed with
  the old password); the first key on an open AP (the first setup) waits for the next AP start (in practice the
  restart that ends the setup or the Wi-Fi setup wizard, section 26, or any restart), so the client setting up the
  device is not dropped; log `net: admin password set - configuration AP stays open until its next start`. There is
  no timer that re-keys an open AP later.
- Timing line (since 0.31.0): a successful setup, login or password change logs one info line
  `auth: password <setup|login|change> (hash <n> ms, product <m> ms)`: the time of the password hash (with the store)
  and of `auth_password_known`; never the password. It replaces the lines `administrator password set|changed`.
- `net::ap_ssid(char (&out)[net::kApSsidCap])` (`net/net.h`, any task, since 0.24.0): the configuration AP name
  `<cfg::kApSsidPrefix>XXXX`, the same text the AP starts with: `XXXX` is the product's suffix (section 4.5, since
  0.27.0) or, without one, the last two bytes of the station MAC (eFuse); false when the MAC read failed (the name
  then ends in `0000`, as the AP's does).
- `hash_stored_password()` (any task) hashes an older stored password for a product's migration;
  `replace_password_hash(req, hash)` stores a hash from a backup restore, ends every session and sets a new session
  cookie on that reply; false (nothing changed) when the store refuses.
- Crash minimal web mode keeps `/api/auth`, `/api/setup`, `/api/login`, `/api/logout` beside the product's list.
- DNS-rebinding guard (since 0.9.26, op. 2026-11-06): every route registered through `register_route` (product routes,
  page files, every method) and the `GET /api/ws` handshake runs `web::host_guard` / `web::host_verdict`
  (`http_server.h`, decision `captive::guard_host`) before its handler. The `Host` header must be exactly one of the
  device's own names: the uplink and link addresses (`net::Status::ip`, `links[].ip`), the AP address, the hostname,
  `<hostname>.local`, and the vhost startupPortal gave the device at its last answered registration
  (`captive::portal_vhost_ok`: `<hostname>.<domain>`), with any `:port` and a trailing dot. Otherwise: a `GET` that
  arrived on the configuration AP is redirected to `http://<AP address>/` (captive portal), anything else gets 403
  `{"error": "nieznana nazwa urządzenia w adresie"}` (the WebSocket a close 1008); one log line per boot. Paths
  `/health` and `/health/*` are exempt: the startupPortal probe calls the registered target (the device address, which
  passes anyway), and a probe through another name must still see the device alive. A proxy under another name than
  the portal vhost no longer reaches the page. A product's own Host check of state changes stays valid (it runs
  after the guard).
- Error replies of the server itself (since 0.9.26, audit W-12): the 404 of an unknown route, 408, 431, 500 and every
  other `httpd_err_code_t` go through the platform's error handler, which adds `X-Frame-Options: DENY` and
  `X-Content-Type-Options: nosniff` to the SDK's default reply and closes the session as before. A product must not
  register its own `httpd_register_err_handler`.
- The web pages' `requestAuth` hook (`web/js/util.js`) is set by a product's page script through
  `setRequestAuth(hooks)`; `/health/live` stays open. `hooks`: `header(password)` returns the `Authorization` value or
  `''`; `refused(status)` sees a 401 or 403 of a request without `password`; `hint` replaces the text of a 401; optional
  `headers()` returns an object name -> value of extra request headers (`{'X-Requested-With': 'fetch'}`). They go with
  every request that carries the login (state changes, `auth` reads, login checks, `ota.js` uploads); the login wins over
  a header of the same name. With the session style of the shared login (the cookie carries the login) `header()`
  returns `''` and `headers()` returns `{'X-Requested-With': 'fetch'}`.

### 4.2 Firmware upload on the page

`setOtaProduct(hooks)` (`web/js/ota.js`), called by a product's page script while the scripts load; a hook left out keeps
its default:

```js
query()                 // text for the query of POST /api/ota, without "?": 'switch=1', or '' (default); asked at every upload
refused(text, resend)   // default none; a refusal with status 409 and field "product" (web::ota_hook_accept): `text` is the
                        // firmware's reason, resend() sends the same image again and asks query() anew; returns text added
                        // behind "Odrzucone: <text>" (page text uploadRejected) with no separator, so it starts with ". ", or nothing
```

### 4.3 What the page must hold for the shared scripts

- `ota.js` reads and writes the page globals `lastStatus` (with `.device.version` after a restart), `statusTimer`,
  `holdPolling` (`log.js` reads it too, 0.12.1: no log read and no read error while it is set), and calls `pollStatus()` and `waitForRestart(onTick)` (async; returns whether the device came back). The
  product's page script defines them.
- `util.js` and `shell.js` need the page skeleton of section 12.2: `#shell-head`, `main` with one
  `section[data-section]` per entry, `#toasts` (toast container), `#dlg` (`dialog`) with `#dlg-title`, `#dlg-body`,
  `#dlg-ok`, `#dlg-confirm`, `#dlg-input`, `#dlg-input-label` and a `button[value=cancel]`, and
  `meta[name="theme-color"]`. The shell makes `#shell-nav`, `#shell-bar` and the sheet when absent.

### 4.4 Page texts (since 0.9.28, W-19, op. 2026-11-06)

The texts the shared page scripts show (`util.js`, `ota.js`, `log.js`, `memory.js`) come from `PAGE_TEXTS` in
`web/js/util.js`; the defaults are the Polish texts of 0.9.27, so a product that sets nothing shows exactly what it
showed before. A product whose page has another language calls `setPageTexts(texts)` from its page script while the
scripts load (before the first page is drawn); a key left out keeps its Polish default. API error texts are not page
texts: they come from the firmware and stay Polish.

- String keys: every key of `PAGE_TEXTS` (list there); `{name}` places are filled by `pageText(key, params)`, so a
  replacement keeps the same places. `locale` (default `pl-PL`) formats numbers (`nf`) and times (`hhmm`, log times).
- Plural keys `logEntryForms`, `memBlockForms`, `memPageForms`: three strings (one, few, many) for `plural()`; a
  language without a "few" form repeats "many".
- Name tables: `netModes` (object per mode, replaces `NET_MODES` keys), `resetNames` (object by the firmware's reset
  name, e.g. `brownout`), `themeNames` (`auto`, `light`, `dark`, `graphite`, `ink` since 0.36.0, `crystal` since 0.37.0), `signalWords` (exactly five strings, no signal to
  very good).
- A key that is unknown, or a value of another type or length, is ignored. `pageText` of an unknown key returns the
  key. The product's own restart and owner names stay in `setPageNames()` (unchanged).
- `netHttpStatus` (since 0.32.0): the fallback text of an error answer without an `error` field, `{status}` = the HTTP
  status (`urządzenie zgłosiło błąd (HTTP {status})`; before 0.32.0 the bare `HTTP <n>`).
- `notify*` (since 0.44.0): the texts of the shared notifier page (§31 Page), defaults in `NOTIFY_TEXTS` of
  `web/js/notify_texts.js` (since 0.49.0; before in `notify_view.js`), added to `PAGE_TEXTS` when `notify_view.js`
  loads.
- `test/web/page_texts_test.js` checks that every key used by the scripts has a default and no Polish literal is left
  outside the table; a new text in a shared script is a new key with its Polish default and an entry in the
  products' language files.

### 4.5 AP name suffix (optional, since 0.27.0)

```cpp
bool net::ap_ssid_suffix(char (&out)[net::kApSsidSuffixCap]); // net/net.h; any task, fast, never waits on a lock
```

- Optional hook: the shared tree holds a weak default (`src/net/ap_ssid_suffix.cpp`) that returns false, so a product
  without it keeps the MAC suffix and builds unchanged (the fixture does).
- true = the AP name is `<cfg::kApSsidPrefix><out>`. The suffix must be 1-4 letters or digits
  (`net_text::ap_suffix_ok`); anything else is refused, the MAC suffix is used and one warning is logged
  (`AP name: product suffix refused, MAC suffix used`).
- The net task builds the name before every AP start, so a changed suffix applies at the next start, also at the
  restart after a changed AP secret (`check_auth_change`); `net::ap_ssid()` returns the same text.
- A product that derives the AP key from the name (section 4.1) must change name and key together: store the new
  suffix only together with a key derived for the new name, never leave a key of another name in force.

## 5. Settings contract

Names: `settings::Settings` in `settings_model.h`, store `config_store` in `core/config_store.h`. Checked at compile time
by `settings_contract::PlatformSettings` (`lib/core/settings_contract`) and `net/internal/state.h`. The shared code takes
`sizeof` of text fields, so they must be arrays; sizes are the product's (the first product's, with the NUL, in brackets).

| Field | Type | First product |
|---|---|---|
| `hostname`, `wifi_ssid` | `char[]` | 33, 33 |
| `wifi_pass` | `char[]` | 65 |
| `net_uplink`, `ap_mode` | `char[]` | 5, 9 |
| `ip_mode` | `char[]` | 8 |
| `ip_addr`, `ip_mask`, `ip_gw`, `ip_dns1`, `ip_dns2` | `char[]` | 16 each |
| `time_zone` | `uint32_t` (exact type; index of `time_zones`) | |
| `ntp_server` | `char[]` | 100 |
| `portal_enabled` | `bool` (exact type) | |
| `portal_url`, `portal_token` | `char[portal_reg::kUrlMax + 1]`, `char[portal_reg::kTokenMax + 1]` (the portal code copies them into these sizes; shorter gives a compiler warning) | 97, 65 |

Functions, in namespace `settings`: `EffectiveIp effective_ip(const Settings &)` with `.dhcp` and text arrays `.addr`,
`.mask`, `.gw` (`.dns1`, `.dns2` read by `ip_config.cpp`); `void copy_network_fields(Settings &dst, const Settings &src)`;
`bool parse_ipv4(const char *, uint32_t &)` (that exact signature).

`net::Status::hostname` (since 0.9.20) is the `hostname` field the net task applies (same size), copied into every
snapshot; shared code that only needs the name reads it there instead of a settings copy (a copy puts the whole
`Settings` on the caller's stack). It follows a settings change at the next snapshot (about 1 s).

`config_store`: `bool init(bool skip_nvs)`, `bool loaded_from_nvs()`, `bool get_into(settings::Settings &)` (true = the
copy was taken under the settings lock; the platform reads it only at the net task start and its settings change,
`net.cpp`), `bool factory_network_into(settings::Settings &)`, `bool add_listener(void
(*)(uint32_t changed))`, and bits `kChangedNetwork`, `kChangedIpOnly`, `kChangedTime`, `kChangedAuth`, `kChangedMqtt`,
`kChangedPortal` (since 0.9.17 the platform no longer reads `kChangedMqtt`; a product may keep it). Since 0.9.26 the
contract has no `settings::Settings get()`: no platform code calls it (a product may keep one of its own).

## 6. RTC `kMagic` per product

`cfg::kRtcDiagMagic` (`uint32_t`) must differ between products. The padded RTC header can otherwise pass after an OTA from
another product, and `planned_restart` is read before the `app_sha` check and interpreted with the other product's list.

## 7. Network extensions

`net/product_state.h`, in `namespace net::internal`:

```cpp
inline constexpr bool kPhyPeriodicRead, kNetShutdown;
struct ProductCtx;                                         // own fields inside Ctx
void product_status_fill(ProductStatus &, const ProductCtx &, bool off);
void volatile_step(uint32_t now);                          // the six: inline no-ops in a product without bindings
void volatile_reapply();
void volatile_drop();
bool volatile_active();
bool om_bind_covers_saved();
bool volatile_unbound();
void net_task_wait(uint32_t period_ms);                    // vTaskDelay, or a wait that runs posted work
```

`kPhyPeriodicRead` (name kept since 0.62.1, Z-1024): true when the product reads the Ethernet PHY registers through
`net::phy_registers()`. Since 0.62.1 nothing reads them periodically: `phy_registers()` asks the net task for one read
of the 32 registers and blocks the caller up to `2 * cfg::kNetTaskPeriodMs + 100` ms (any task but the net task); a
register the EMAC refuses while the esp_eth link check holds the MDIO bus is read once more after 2 ms. With the
constant false, or on a board without clause-22 registers, `phy_registers()` returns false at once and the request
path is not linked. The registers are still read and logged once per link change on every RMII board.

The product may implement them in its own `.cpp` of the net task, reading `net/internal/state.h`. That header is
extension API for this use: `update_snapshot()`, `apply_ip_config()`, `wake_net_task()`, `s_up`, `s_mutex`,
`s_ctx.cfg`, and `link::find()` of `net/link/link.h`, as the first product's `net/volatile_bind.cpp` uses them. Net task only,
`s_mutex` with a timeout. Any other `internal/` name is not contract and may change.

Address fields of `net::Status` (the snapshot of `net::status()`, published by the net task under `s_mutex`): `ip`,
`mask`, `gw`, `dns1`, `dns2` are the dotted IPv4 values of the uplink interface (the Wi-Fi station while connected,
or Ethernet with an address), DHCP lease or static values alike, empty while it has no address (`ip` then holds the
AP address while only the AP runs; `dns2` stays empty instead of `0.0.0.0`). Since 0.11.0 `dhcp` (bool) is true when
that address came from DHCP (the netif's DHCP client runs, `esp_netif_dhcpc_get_status()`), false for a static
address and while not connected; it is filled in the same snapshot step as `ip`. A page line "Adres z DHCP: {ip} ·
maska {mask} · brama {gw} · DNS {dns1}" reads these fields (no new mask, gateway or DNS fields: they existed).

TCP connect from a task with a PSRAM stack aborts in lwIP (`lwip_hook_tcp_isn`): a product with such a task posts the
connect to the net task through `net_task_wait()`.

Waking the net task (since 0.9.29): a product that posts work for the net task (e.g. a connect request) calls
`bool net::internal::wake_net_task()` after posting. It sends one task notification (`xTaskNotifyGive`), from any task
but not an ISR, and returns false while the net task does not exist yet; the product's `net_task_wait()` receives it with
`ulTaskNotifyTake(pdTRUE, ticks)` and runs the posted work. A product never reads `s_task` itself.

`cfg::kSocketPlan` (`socket_budget::Plan`, in this order): `http_fixed`, `http_clients`, `http_clients_tftp`, `product_udp`,
`tftp`, `telnet_log`, `telnet_shell`, `mqtt`, `product_tcp`, `reserve`, `portal` (last, default 0). `product_udp` and
`product_tcp` are the product's own services. The portal client gets its socket one of two ways, and a build without
either stops at a `static_assert`:

- Own: `portal` = 1 (counted in the worst case). No service list entry and no reserve needed, no placeholder cost.
- Borrowed: `portal` = 0 and `reserve` >= 1. It may open while `reserve_used + shell_extra < reserve`, reading the services
  `ModbusTcp` and `TelnetShell` of the list, each counted as 0 when the list has no such entry.

### 7.1 startupPortal discovery (since 0.9.17)

With an empty `portal_url` the portal task looks for the registry in this order; the first `GET /api/register/ping`
answer `{"service":"startupPortal"}` wins:

1. `http://<net::portal_discovery_host(cfg)>:8098`: the product's portal name (a deployment fact, so it comes from the
   product's `net/product_net.h`, never from this tree; since 0.9.18 a hook that may read the settings). The net task
   calls it on its settings copy at the start of every discovery round; the pointer must stay valid while that copy
   lives (point into it or at a static string). `""` skips this step. A product that keeps the name in its settings
   must report a change of it in the `config_store::kChangedPortal` group: that restarts the registration and the next
   discovery uses the new name without a restart. Resolved through DNS
   (`kPortalDnsTimeoutMs`), pinged (`kPortalPingTimeoutMs`).
2. One mDNS query (PTR `_startup-portal._tcp.local`, from an ephemeral UDP port to the mDNS group, IP TTL 255, on the
   interface of the own uplink address), answers read for `cfg::kPortalMdnsTimeoutMs`: the SRV record of a portal
   instance gives the port, the A record of its target (else the sender) the address; it must be RFC 1918 and the port
   1..65535 (`lib/net/net_portal_reg` `portal_mdns.h`). That address is pinged.

The optional `portal_token` is sent only to the configured URL (since 0.10.5): a registry found by discovery gets no
`Authorization` header, since any LAN host can answer the ping or forge an mDNS announcement. A stored token without
a URL stays valid; it is just not sent.

Nothing found: state `not_found`, backoff, log `not found (<name>, mDNS); set the portal URL` once per episode. A found
registry is searched again after 3 failed registrations at it. The MQTT broker host is no candidate (removed in 0.9.17
with `kPortalBrokerCandidate`; the portal is never assumed to run next to the broker). The mDNS UDP socket is the portal
client's socket of `kSocketPlan` and is closed before the ping opens its TCP connection, so one job never holds two.
The ESP-IDF `mdns` component is not used: not every product starts it (starting it only for this lookup would add
its task and RAM), and the one-shot query from an ephemeral port works next to a responder a product may run.

### 7.2 startupPortal tile description (since 0.9.31)

The `description` field of the registration body is the product's text: `const char *net::portal_description()` of
`net/product_net.h`, a static Polish string without quote, backslash or control character (such a text, or `nullptr`,
makes the body refused and the registration never sent). Each product supplies its own text; the fixture
`"Fixture – sterownik ESP32"`. Until 0.9.31 the tree sent one fixed text for every product.

### 7.3 Device clock in the web API (since 0.12.0, op. 2026-11-11)

SNTP keeps running in the net task with the zone and server of the settings (`time_zone`, `ntp_server`). New in
0.12.0, all optional for a product (nothing changes without them):

- `net::request_time_sync()` (any task, one atomic store): "sync now". The net task restarts the running SNTP client
  once at its next step (`sntp_restart()`, which sends a request at once), or starts it with the settings when no
  uplink came up since boot; never from the httpd task. Decision `core_clock::sync_step()`.
- `net::Status::last_sync_epoch` (`uint32_t`): Unix time of the last SNTP answer since boot, 0 = none yet (the SNTP
  callback stores it; `time_synced` and `time_source` stay as they were).
- `web::fill_time_status(JsonObject o)` (`web/api_time.h`): the time status object for the product's status reply
  (the product picks the key, e.g. `time`):

  | Field | Type | Meaning |
  |---|---|---|
  | `synced` | bool | the system clock is set (at or above 2023-11-14, `core_clock::kMinValidEpoch`) |
  | `source` | string | last setter: `none`, `rtc` (board RTC at start), `ntp`, `set` (SetDateTime), `kept` (kept over a software restart) |
  | `local` | string | `YYYY-MM-DD HH:MM:SS` in the configured zone; only while `synced` |
  | `epoch` | number | Unix time now, 0 while not synced |
  | `last_sync_epoch` | number | Unix time of the last SNTP answer since boot, 0 = none |

- Route `POST /api/time/sync` (`web::register_time()`, `web::kTimeRoutes` 1, `web/routes.h`; the product registers it
  in `register_all_routes()` and adds `kTimeRoutes` to its route count): login and CSRF (`require_auth`), no body.
  200 `{"ok": true}` = the request is posted (the sync itself follows within seconds: the page reads the time status
  again and compares `last_sync_epoch`); 409 `{"error": "brak połączenia z siecią, synchronizacja czasu niemożliwa"}`
  while no uplink has an address; 401/403 as every state change (4.1). A request while one is pending is merged.
- `GET /api/logs` (open read, gate `allow_read`) answers since 0.12.0 also `epoch` (Unix time now, 0 while the clock
  is not set) and `uptime_ms` (the log time base, `millis()`, at the start of second `epoch`; the reply's own
  `millis()` while `epoch` is 0): an entry stamped `t` happened at `epoch * 1000 + (t - uptime_ms)` ms Unix time
  (signed 32-bit difference over the `millis()` wrap), exact to the millisecond (`core_clock::log_clock()`). The log
  view (`log.js`) shows each entry as local `YYYY-MM-DD HH:MM:SS` while `epoch` is set, else seconds since start with
  the note `logUptimeNote` above the list (an element `p#log-clock.log-clock` it makes before `#log`); the saved file
  gets `YYYY-MM-DD HH:MM:SS.mmm` the same way.

## 8. Tuning constants

`namespace cfg` holds `struct TaskSpec {name, stack_bytes, priority, core, psram_stack}` and every name of
`fixture/src/app/app_config.h`, with its type: tasks `kTaskNet`, `kTaskLog`, `kTaskPortal`, `kHttpd*`; watchdog `kWdt*`,
`kTaskAliveMs`; crash `kCrash*`, `kSafeModeCrashThreshold`, `kSwRestartRescueThreshold`; OTA `kOta*`; memory
`kMemThresholds`, `kHeap*`, `kMallocExtmemThreshold`; file system `kFs*`, `kBootMark*`; log `kLog*`, `kIdfLogMinFreeStack`;
network `kWifi*`, `kEth*`, `kAp*` (with `kApChannelSurvey` since 0.29.0, section 25), `kNet*`; portal `kPortal*` (`kPortalMdnsTimeoutMs` since 0.9.17, section 7.1); CPU load `kCpuLoad*` (section 18); web `kHttp*`, `kStatusCacheMs`, `kAssetMaxAgeS`; sockets
`kSocketPlan`,
`kLwipMaxSockets`. Only with `notify/notify_product.h` (since 0.42.0, section 31): `kNotifyTickMs` (`uint32_t`, the
policy tick, 15000 in the source), `kNotifyTestWaitMs` (`uint32_t`, the longest wait of the test route for the owner
task, 1000 in the source) and `kNotifyLockWaitMs` (`uint32_t`, the wait for the settings and publish locks). Only with
`notify/notify_https_product.h` (since 0.43.0, section 31): `kTaskNotifyHttps` (`TaskSpec`, internal stack, source
8 KB), `kNotifyHttpsStepMs` (`uint32_t`, longest wait of one client call, 3000 in the source; with the 1 s slice and
2 s of TLS work below `kWdtTimeoutMs`) and `kNotifyHttpsConnectMs` (`uint32_t`, connect and handshake limit, 10000 in
the source, above the step). Since 0.63.0 `kTaskFlashIo` (`TaskSpec`) and `kFlashIoTimeoutMs` (`uint32_t`), section 32. `kFsDirs` lists the directories created at mount. The compiler names a missing one.

Crash retry (since 0.10.5, op. 2026-11-10): a boot on which the crash escalation left anything out (level not
`Normal`) restarts by itself with `RestartReason::CrashRetry` after 30 min of uptime, at every level, Rescue included;
the restart is not counted as a crash and the counters were already cleared by the stable run
(`kCrashStreakResetAfterMs`), so the next boot starts every part again. The delay is a platform value
(`supervisor::internal::kCrashRetryDelayMs`), not a product constant; it is asserted longer than
`kCrashStreakResetAfterMs`. The status object `device.safe_mode` (`supervisor::fill_safe_mode()`) carries
`retry_in_s`: whole seconds until that restart, 0 when none is pending.

Foreign core dump (since 0.60.0, openClu Z-997): `bool supervisor::coredump_foreign()`, next to
`supervisor::coredump_info()`, is true when a core dump is present and the app ELF SHA-256 in its summary belongs to
no image that has run on this device under this product. At every boot `early_init()` reads the list of the last 4
images seen (NVS namespace `plat_img`, blob `seen`, ELF SHA prefixes of `CONFIG_APP_RETRIEVE_LEN_ELF_SHA` = 9 hex
characters, newest first), decides, then adds the running image; the list is written only when it changes. The dump
SHA is compared with the running image and every listed one over their common length
(`crash_escalation::dump_is_foreign()`). Not foreign: a dump of the same product's previous version after an OTA
update, and a dump of a new image that crashed and was rolled back (both booted here, so both are listed). Foreign: a
dump of the other product or of a factory demo. The list belongs to the product named in `plat_id` at that boot
(read before `product_switch::check()`); with another product's id or none it counts as empty and is replaced by the
running image. When `esp_core_dump_get_summary()` refuses the dump (since 0.60.2; e.g. format 0x0100 of a factory
demo, 20-byte header without `chip_rev`), the boot logs the reason as a warning and takes the SHA from the dump's
ELF note `ESP_CORE_DUMP_INFO` (type 8266, descriptor: version word, then the SHA as a hex string), read from the
partition in reads of at most 76 bytes (`core_dump_note::app_sha()`, `lib/core/core_dump_note`). The same fallback runs when the summary succeeds but gives an empty or non-hex SHA (since 0.61.1: the IDF summary
assumes a 24-byte header and misreads an older-format dump). Unknown is not
foreign: an unreadable `plat_id`, or a dump whose summary and note both give no SHA, gives false. Fixed at start, read from any
task; false after `coredump_erase()`. The crash-loop escalation counts crashes by reset reason; the dump only names the
culprit task, and a foreign dump names none.

`kTaskPortal.psram_stack` stays `false` (a compile-time check since 0.9.14): the portal task opens TCP connections, and
with lwIP core locking a `connect()` on a PSRAM stack aborts in `lwip_hook_tcp_isn`.

`kHttpRecvTimeoutS` * 1000 stays below `kWdtTimeoutMs`, a compile-time check since 0.9.4: a request body that stops
arriving is refused before another receive wait would reach the request watchdog, and every received piece feeds it. With
5 s and 10 s a stalled body ends after one receive timeout, about 5 s after its last data, ahead of the retry count
`kHttpBodyRecvRetries` and the whole-body deadline `kHttpBodyDeadlineBaseMs` + `kHttpBodyMinBytesPerS`, which still bound
a slow body that progresses.

`kAssetMaxAgeS` (`uint32_t`, since 0.9.5) is the browser lifetime in seconds of a page file. 0 keeps every file on
`Cache-Control: no-cache`. Above 0, a file that is not an HTML page and is asked for with `?v=` equal to the current
page set hash gets `max-age=<n>, immutable`; `/`, other HTML pages and an old or missing `v` stay on `no-cache`. ETag
and 304 stay in every case. `scripts/build/embed_web.py` writes `?v=` into `<link>` and `<script>` references to
embedded CSS and JS files and into template literals that build such an address (`` `/js/${name}.js` ``, with a following
`` + (x ? `?try=...` : '') `` turned to `&try=`); a reference that already has a query, a page file address in a plain
string, and references from CSS or JS files are not rewritten, and those files stay revalidated.

## 9. Board spec

The product's `lib/.../board_spec` library holds `board_types.h` and `board_check.h` (with
`board_model::chip_name(Chip)` and `image_chip_refusal(uint16_t, uint16_t)`), built from `lib/core/board_base` of this
tree:

- Features: a struct with at least the seven `bool` fields of the concept `PlatformFeatures`, by name in any position:
  `wifi`, `ethernet`, `eth_spi`, `usb_console`, `psram`, `rtc`, `mqtt_tls`. Shared code reads no other field:
  `check_platform_clean.py` enforces it.
- Spec: the concept `PlatformSpec` (`chip`, `pins`, `pin_count`, `netifs`, `netif_count`, `variants`, `variant_count`,
  `features`), and `id`. Variant: derived from `VariantBase`, fields in that order.
- `board::kLimits.buffers.log_tail_bytes`; `board::kPlacement.psram_first`, `.log_boot_steps`.
- `board_spec` must be in `lib_deps` (section 1).

## 10. Start order and the first `WiFi.mode` (gap E)

Order in the product's `setup()`: `supervisor::watch_early_setup()`, on a board with PSRAM
`heap_caps_malloc_extmem_enable(cfg::kMallocExtmemThreshold)` (without it every malloc stays in internal RAM; under an
`if constexpr` on the product's own switch), `mem_registry::init()`, `mem_steps::init()` (without them the memory page
says the block registry is unavailable), `applog::init()`, `board_status::init()`,
`supervisor::early_init()`, `applog::start_console()`, `config_store::init(supervisor::settings_defaults())`,
`core_fs::init()`, `product_switch::check()` (since 0.9.13, section 19), `net::start()` (with
`expect_task(Task::Net)`), `web::start()` unless `web_mode()` is `Off`,
`supervisor::setup_done()`. Static constructors in product `src/` run before all of this. `config_store::init` and
`core_fs::init` may swap when the product's store needs the file system: `src/core/fs` and its libraries use nothing of
the settings or the store.

The first `WiFi.mode` does not have to come from `net`. A product whose library starts the station itself (HomeSpan:
all static constructors, `initArduino`, `init()`, `Span::init`, then `WiFi.mode`) must know that:

- Without it, `sta_init` in `net/link/wifi_sta.cpp` calls `WiFi.mode(WIFI_STA)` first, and the net task start stores the
  power save state before that call (`power_save_start`).
- With it, `power_save_start` and `setHostname` take effect only after the station started, under the library's order.
- `net::kWifiModeUnused` is the one mode `sta_deinit` and the AP stop use when Wi-Fi is not in use (`WIFI_OFF` in the first product);
  a product that must keep the driver alive sets another.
- `sta_stop` in `net/link/wifi_sta.cpp` calls `WiFi.disconnect(true, false)`, which reaches `STA.end()` and turns the
  station off regardless of `kWifiModeUnused`. It runs only on the shutdown path, so a product that needs the radio on
  must keep `kNetShutdown` false.

## 11. Product data of the scripts

The product's `scripts/build/project_config.py` holds every path and name the scripts read; `fixture/scripts/build/
project_config.py` lists all of them. `PIO_PRODUCT` (since 0.17.1) names the isolated PlatformIO environment
(§1, Build environment). Its `FEATURES` extends `features_base.BASE_FEATURES`; `preview_product()` returns
the module with the preview routes (`AUTH_FIELDS`, the names of the password-set and logged-in fields of `/api/auth`;
`GET_FIXTURES`, `POST_OPEN`, `init_state`, `adjust_status`, `get_route`, `post_route`,
`put_route`); `PREVIEW_PASSWORD` is the admin password of the preview mock (`MOCK_PASSWORD` of
`web_preview.py`) in a scenario with `auth.enabled`, a value no device has, used by `web_shots.py --login` for a real
`POST /api/login`; since 0.9.30 the mock answers the session login of §4.1 (cookie, CSRF header, lockout, setup gate),
and `POST_OPEN` routes pass without a session once a password is set; `SYMBOL_FIXTURE_DIR` holds `expected.txt`, `firmware.map`, `firmware.nm` of the rules in `SYMBOL_RULES` (`None` or empty
rules: the self-test has nothing to run); optional `NON_BOARD_ENVS` lists envs without a board, names without `env:`, that
`board_features --check-all` and the other per-board checks skip, besides `native` and `native_cov`; `WEB_STRIP_PAGES`
(page -> script elements) and `LAYOUT_SAMPLES` (env, board and variant samples with their class) feed the tests of
`web_strip.py` and `bin_layout.py`.

Optional `COVERAGE_BASELINE` (since 0.9.29, X-01): path, relative to the product root, of the per-library coverage
baseline (JSON `{"<area>/<lib>": {"line": 87.5, "branch": 70.1}}`, committed). `scripts/test/coverage.sh --ratchet`
fails (exit 1) when a library's line or branch coverage is below its stored value, and exits 2 without the setting or
the file; a library new to the file or missing from the report only warns. `--ratchet-update` raises the stored values
to the current ones (never lowers them) and is run after a coverage batch; the fixture's file is
`test/coverage_baseline.json`.

Optional `SCRIPT_AUTH` (since 0.9.14) is the login of `flash.py --ota`, `ota_upload.py` and `coredump.py --ota`
(`scripts/flash/device_http.py`), a dict whose keys override these defaults:

| Key | Default | Meaning |
|---|---|---|
| `style` | `"basic"` | `"basic"`: `Authorization: Basic` on every request; `"session"`: login once, cookie after |
| `user` | `"admin"` | user name of the Basic style |
| `password_env` | `"ADMIN_PASSWORD"` | environment variable that gives the password when `--password` is left out |
| `login_path` | `"/api/login"` | session: `POST {"<password_field>": "<password>"}`; 200 + `Set-Cookie` = logged in |
| `logout_path` | `"/api/logout"` | session: `POST` at the end, best effort; skipped after a firmware upload (restart) |
| `password_field` | `"password"` | session: name of the password in the login body |
| `headers` | `{}` | session: extra headers of every request, e.g. `{"X-Requested-With": "fetch"}` |

Every request, in both styles since 0.9.29 (session only before), carries `X-Requested-With: fetch`, `Host`
(`<host>[:<port>]`) and an equal `Origin` (`http://<Host>`), which a CSRF and own-host check (section 4.1) accepts, so a
product may require that check also on the routes its scripts use while it still takes Basic (W-05); a `headers` entry
of the same name overrides the default. An unknown key or style stops the script with exit code 2. The password is never
printed. An upload the device refuses before its body arrived (the connection is reset during the send) still shows the
device's answer. `flash.py --switch` sends the query `switch=1` of section 4.2 (with `--force`: `?force=1&switch=1`).

`check_targets.py` runs in the product's and in the fixture's configuration and includes `check_platform_clean.py`.

Optional exceptions of the environment rule (since 0.57.0, opt-in; section 1, "No operator environment"): the tree
holds the mechanism only, every literal and path of an exception stays in the product's repository.

- `ENV_LITERAL_ALLOWED`: dict `"<path>:<literal>" -> "<why>"` for `check_targets.py`. The path is relative to the
  product root and names a file of the product, never one below `platform/` (the tree's own exceptions stay in
  `_ENV_LITERAL_ALLOWED`); the literal is the value as the check reports it (`app/secrets.h` for a secrets include, the
  address, the host name). Errors: not a dict, a key without `path:literal` form, a `platform/` path, an empty why
  text, and a stale entry that exempts no finding any more; an entry of an absent file that git ignores (e.g.
  `src/app/secrets.h` in a fresh clone) is not stale.
- `RELEASE_PATTERN_ALLOWED`: dict `"<kind>:<value>" -> "<why>"` for `scan_release.py`; kind `private address`,
  `home host` or `secrets include`, value as found in the image. It exempts only pattern findings of that kind and
  exact value; deny-list values (those go into `release_scan_allow.txt`), absolute paths, NAS metadata, the build
  machine tokens and the `--public` checks are never exempted, and with `--public` the table is not used at all. A
  malformed table stops the scan with exit 2; an entry that exempts nothing in the files of the run is a finding
  (`stale exception`), so a run over sets that lack the value reports it.

Both tables are absent in the fixture; a product without them gets the rule unchanged.

## 12. Page shell and style sheet: `web/platform.css`, `web/js/shell.js`

Since 0.10.0 (op. 2026-11-07, `docs/mobile-ui.md` §7 Ownership) espPlatform owns the look and the shell of the device
page: the tokens, the base element rules, the page shell (header, tab bar, side navigation, bottom sheet, session lock,
hash routing) and the shared components. A product supplies only its section table, its sections (pages), its own
components and its texts. Breaking for both products (0.10.0 MINOR, operator rule for MAJOR). Design values and
reasons: `web/design.md`.

### 12.1 Load order and `<head>`

Platform first, product after: `platform.css` before the product's style sheet, `util.js` and `shell.js` before the
product's page script. A product style sheet holds only product components: no token (12.6), no base element rule, no
shell or shared component rule. The `<head>` holds:

```html
<meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1, viewport-fit=cover">
<meta name="theme-color" content="#0b1018">
<script>/* theme before the first paint: dark unless "light" or "auto" is stored */
  try { const m = localStorage.getItem('theme'); const r = document.documentElement;
    r.dataset.themeMode = m === 'light' || m === 'auto' ? m : 'dark';
    r.dataset.theme = m === 'light' || (m === 'auto' && !matchMedia('(prefers-color-scheme: dark)').matches)
      ? 'light' : 'dark'; } catch (e) { /* storage blocked: dark */ }</script>
<link rel="stylesheet" href="/platform.css">
<link rel="stylesheet" href="/style.css">
```

Calm look (0.36.0, op. 2026-11-21): a product that writes `data-look="calm"` on `<html>` (static attribute) opts into
the calm token block of `platform.css` (flat surfaces, opaque header without blur, no resting card shadow, weights
550/650, sentence-case table heads and eyebrow, radii 4/6 px, `--r-tag` 4 px, no header title from 960 px). Without
the attribute every value stays as in 0.35.0 (Panel). The block comes after the light block; later theme blocks follow
it.

A product may add `onerror` retries to the links. `util.js` keeps `meta[name="theme-color"]` on `--plate` of the theme
in effect; the stored values are `light` and `auto`, dark is no stored value.

Five modes (0.36.0, op. 2026-11-21): `THEMES` = `auto`, `light`, `dark`, `graphite` („grafit”), `ink` („tusz”);
`data-theme` is the mode, except `auto` (light or dark by the system). A product that offers the theme sheet (hook
`themeSheet`, 12.3) extends its head script to accept the stored values `light`, `auto`, `graphite`, `ink`
(`data-theme-mode` = the value, `data-theme` = the value with `auto` resolved by the media query, anything else or
blocked storage → dark); the static `meta theme-color` stays `#0b1018` and `applyTheme` corrects it at the shell
start. Without the hook (Panel) the head script above stays valid: the button cycles dark → light → auto, and a stored
`graphite` or `ink` goes to light on the next click.

Six modes (0.37.0, op. 2026-11-21): `crystal` („kryształ”, light grouped lists after the published Human Interface
Guidelines idioms, no vendor name) joins `THEMES` after `ink`; a product with the theme sheet adds `crystal` to the
stored values its head script accepts. Without the hook nothing changes; a stored `crystal` goes to light on the next
click like `graphite` and `ink`.

### 12.2 Page skeleton

The elements the shell and the shared scripts need. The shell adds the title, the access text, the access and theme
buttons to `#shell-head`, fills `#shell-nav` and `#shell-bar` (adds them when absent) and makes the sheet
`dialog#sheet.sheet` itself. Product header content (status, version) goes in one `<span class="head-extra">` in
`#shell-head` (0.10.1): beside the title from 560 px, a second header row below, so the section title stays readable
at 360-390 px.

```html
<a class="sr-only" href="#content">Przejdź do treści</a>
<header id="shell-head"><a class="brand" href="#">Product</a></header>
<nav id="shell-nav" aria-label="Sekcje"></nav>
<main id="content">
  <section data-section="overview" hidden><h2>…</h2>…</section>
  <!-- one section per entry of the section table -->
</main>
<nav id="shell-bar" aria-label="Sekcje"></nav>
<div id="toasts" class="toasts" aria-live="polite"></div>
<dialog id="dlg" aria-labelledby="dlg-title">
  <h2 id="dlg-title"></h2><div id="dlg-body"></div>
  <div id="dlg-confirm" class="dlg-confirm" hidden><label id="dlg-input-label" for="dlg-input"></label>
    <input id="dlg-input" autocomplete="off"></div>
  <div class="row"><button value="cancel">Anuluj</button><button id="dlg-ok" class="primary">OK</button></div>
</dialog>
```

### 12.3 Section table and hooks

Public functions of `shell.js` (globals of the page; `test/web/shell_test.js` holds this list against the file):

```js
defineSections(list, hooks)    // once while the scripts load; list [{id, label, labelWide, icon, place, session,
                               //   shown, advanced, group}]
refreshSections()              // re-reads every shown(); leaves a section no longer shown; Promise<bool>
route()                        // shows the section of the address hash; called on hashchange; Promise<bool>
setAccess({passwordSet, loggedIn, setup}) // after every login check; header text, button, html.logged-in;
                               //   optional `setup` true (0.60.0): html[data-shell-setup] hides #shell-nav,
                               //   #shell-bar, #access-state, #access-btn during first-run setup; omitted = as before
openSheet({title, body, actions, onAction}) // bottom sheet; Promise of the chosen action id or null
closeSheet()                   // closes the open sheet (its promise resolves null)
searchField(id, onInput)       // .search element
saveBar({onSave, onCancel, form, help, status, stickyWhenDirty}) // {el, setDirty(on, {changed, restart}),
                               //   setStatus(text, kind)} of a .savebar (form 0.10.2, rest 0.10.3)
icon(name)                     // inline <svg class="icon"> of SHELL_ICONS (aria-hidden; a text label goes beside it;
                               //   outline icons on a 24 x 24 view box since 0.38.0)
openLogin(reason)              // login sheet from code (0.10.1, reason 0.10.2); Promise<bool>: true after login
loginError(e)                  // text of a failed login request (ApiError) for the login hook (0.10.2)
setBadge(id, n)                // count n, or true = flag "!" (0.35.0); null, 0, false = none; on the tab, side
                               //   entry and "Więcej" row (0.10.1)
refreshLockBar()               // re-checks the login bar after the product drew a section (0.11.0, hook lockBar)
```

Icons (0.38.0, op. 2026-11-22): `SHELL_ICONS` holds outline icons from Lucide 0.460.0 (ISC) for every product, the
same 18 keys as before (`overview list home warning gear plug chip memory wrench more search close sun-moon lock file
wave-square bell qrcode`), one path each on a 24 x 24 view box; `.icon` draws them with a round 2-unit stroke in
`currentColor` and no fill. A product that colours an icon sets `color` (or `stroke`), not `fill`. An unknown key
draws `more`. The solid Font Awesome set of 0.10.0-0.37.2 is gone; there is no option to keep it.

Internal (no product calls them): `checkSections`, `sectionEl`, `visibleSections`, `navLink`, `renderNav`,
`markCurrent`, `openMoreSheet`, `showSection`, `sheetEl`, `loginSheet`, `accessButton`, `lockClick`, `nextTheme`,
`storeTheme`, `openThemeSheet`,
`startShell`, `badgeLink`, `moreDot`, `focusContent`, `lockedTarget`, `isField`, `lockField`, `focusHeading`,
`tryLogin`, `lockReason`, `trackHeadHeight`, `isWide`, `entryLabel`, `setTitle`, `leaveAllowed`, `markSaveBar`,
`loginBusy`, `shownEl`, `lockedControlShown`, `lockBarEl`, `moreRows`, `storedAdvanced`, `setAdvanced`,
`advancedSwitch`, `entryPlace`, `entryGroup`, `placedSections`, `navGroupList`, `groupOpen`, `setGroupEl`, `groupEl`,
`groupedNodes`, `groupDots`, `openGroupOf`.

- Hook `themeSheet()` (0.36.0) → `{help, helpButton}`: with it the header button `#theme` is an icon only
  (`aria-label` = `themeLabel` of the mode in effect, no `.lbl`) and opens a sheet titled `themeSheetTitle` with a
  `fieldset.theme-modes` of six radios (0.37.0; five in 0.36.0; `.theme-choice`: name from `themeNames`, one line
  `themeDescAuto|Light|Dark|Graphite|Ink|Crystal`), legend = `themeLabel` of the mode in effect with `helpButton` and `data-help` = `help`; a change
  applies and stores at once (dark removes the stored value), Close or Esc closes. Without the hook nothing changes:
  the icon-only button comes only with the hook; without it `#theme` keeps its `.lbl` text from 960 px and cycles
  dark → light → auto (0.37.0 note, no behaviour change).
- `openLogin()` (0.10.1): `request()`/`api()` of `util.js` call it when a state change (not `GET`, no explicit
  `password`) answers 401: after a successful login the request is sent once more; a cancelled login or a second 401
  rejects with the `ApiError` (no loop). Concurrent callers share one sheet. Since 0.10.4 the login of a queued
  `api()` request runs outside the queue: the failed attempt releases its slot, other queued requests go on while the
  sheet is open, and the retry is queued as a new item; `request()` (unqueued) keeps its own retry.
- `openLogin(reason)` (0.10.2): `reason` is one line above the password field saying why the login is needed (none
  from the header button). The session lock passes the control's `data-auth-reason` (on the control or its locked
  area), else `shellReasonField` for a text field and `shellReasonAction` for any other control; the 401 retry of
  `request()` passes `shellReasonRequest`. Concurrent callers share the sheet of the first one.
- Login errors (0.10.2): the sheet refuses an empty password itself (`shellLoginEmpty`, no hook call). The `login`
  hook resolves `true` after a login, `false` for a wrong password (`shellLoginRefused`) or a text shown as the error;
  a thrown error goes through `loginError(e)`. `loginError(e)`: status 0 → `shellLoginNoLink`, 429 →
  `shellLoginLocked` with the time left from `e.retryAfter` (the `Retry-After` header the firmware sends since
  0.10.2, `fmtDuration`), without it `shellLoginLockedSoon`; 401/403 → `shellLoginRefused`; else the server's
  message. A product's hook: `try { await api('/api/login', …); return true; } catch (e) { return loginError(e); }`;
  the hook may use `api()` also when the login was opened by a queued request's 401 (0.10.4; before, it deadlocked).
- `saveBar({onSave, onCancel, form})` (0.10.2): `setDirty(on, {changed, restart})` shows under "Niezapisane zmiany"
  one line with the labels of the changed fields (`shellChanged`) and one with the restart note
  (`shellRestartNote`) when `restart`; both hidden when absent. `form` (id of a `<form>`): Save is that form's submit
  button (`form` attribute, so the bar may sit outside it), the browser checks the fields, Enter in a field saves and
  `onSave` runs on the form's `submit` (the default send is stopped). The button word is `shellSave` ("Zapisz") on
  every bar; with `restart` it reads `shellSaveRestart` ("Zapisz i uruchom ponownie", 0.10.3). Below 560 px the text
  takes the first row and the buttons share the second (Save two thirds). 0.10.3: without `onCancel` there is no
  Cancel button; `help` (an element, e.g. a "?" button with `data-no-lock`) sits beside the text lines in the text
  row; `status: true` adds a status line (`setStatus(text, kind)`, kind `''`/`ok`/`warn`/`err`, empty text hides it)
  shown only while nothing is pending, and the bar then stays visible at rest (Save and Cancel hidden, class `dirty`
  while pending); `stickyWhenDirty` keeps the resting bar a plain line at the end of its section and makes it sticky
  only while changes are pending.
- `setBadge(id, n)` (0.10.1): the count (above 99 shown as "99+") sits after the label and in the link's
  `aria-label` ("Lista (3)"); the tab bar's "Więcej" button gets a dot (`.has-badge`, `aria-label` "Więcej (nowe)")
  while one of its shown entries has a count. Kept over redraws. Flag (0.35.0): `setBadge(id, true)` shows the same
  pill with „!” and `aria-label` "<label> (<shellBadgeFlag>)" (page text, default "wymaga uwagi"); it lights the
  "Więcej" dot like a count; `false` removes it.
- Navigation groups (0.35.0, opt-in by the hook `navGroups`): `navGroups()` returns `[{id, label, open}]` (`open`:
  expanded by default). An entry joins a group by `group` (a string id or a getter; absent, `''` or an unknown id =
  no group). With the hook the side navigation shows the shown entries without a group first, then one
  `details.nav-group` per group with at least one shown entry (`summary.nav-legend` = `label`, a chevron), entries in
  table order and regardless of `place`; no `shellNavRest` legend. The "Więcej" sheet shows its shown `more` entries
  in the same layout, then the advanced switch row; tab entries are not repeated. Open state: from `open`, except
  that the group holding the section shown on page load opens; a user's toggle is kept in the shell's memory for the
  page's life (the same in the side navigation and the sheet, kept over `refreshSections()`), never stored. A badge
  on an entry inside a closed group puts a dot (`.has-badge`) on its summary. Without the hook nothing changes.
- Sheets (0.10.6, R04-02): opening a sheet while one is open resolves the old one with `null` at once
  (`shell.sheetDone`); each open carries a token (`shell.sheetToken`) and its `close` listener ignores a stale close
  event of a replaced sheet or one that arrives while the dialog is open again, so the new sheet's promise resolves
  only on its own close. Enter (also the phone "Go" key) in the login sheet's password field runs the login button
  once; it is ignored while a login request runs (R04-01).
- Login busy state (0.11.0): while the login request runs the sheet's login button is disabled, carries class `busy`
  (a spinner before the text, still under `prefers-reduced-motion`), `aria-busy="true"` and the text `shellLoggingIn`
  (default "Logowanie…"), and the password field is `readOnly`; a refused or failed login puts both back and shows
  its error as before. An empty password sends no request and shows no busy state.
- Login bar (0.11.0, opt-in by the hook `lockBar`): `lockBar()` returns `{title, text, help}` (strings; `help` a help
  key the product's "?" mechanics read, may be empty). With the hook the shell keeps one element `#shell-lockbar`
  (`div.lockbar`, `role="note"`) at the end of `main#content` (else the first `main`): `icon('lock')`, a bold
  `.lockbar-title`, a muted `.lockbar-sub` and a button `.lockbar-login` with `shellLogin` that calls `openLogin()`,
  marked `data-no-lock` and carrying `data-help` = `help` when given. It is shown only while a password is set, there
  is no session, the section on show holds a control (`button`, `a`, `input`, `select`, `textarea`; or a locked
  control itself) inside `SHELL_LOCKED` and not inside `SHELL_EXEMPT` that is on show (no `[hidden]` ancestor and a
  box on the page), and no save bar with pending changes is on show (a resting status bar does not hide it). The
  texts are read from the hook at each show. It is re-checked on every route, by `setAccess()`, when a save bar
  changes its pending state and when the product calls `refreshLockBar()` (after it drew or redrew a section).
  Without the hook nothing changes: no element, no check.
- Advanced view (0.22.0, opt-in by the hook `advancedMode`): one switch lets the user of a product hide what the
  product calls advanced; each product decides alone what that is, the shell only switches. The product marks a
  section entry with `advanced: true` (out of both navigations and of the routing while the view is simple: its
  address shows the first entry) and any element of the page with the attribute `data-advanced` (`platform.css` hides
  it with `display: none !important` while `<html>` lacks class `advanced`); an element that is advanced only in some
  state gets or loses the attribute when the product draws it. `advancedMode()` returns `{help, helpButton,
  defaultOn}`, each optional: `help` a help key put as `data-help` on the switch, `helpButton` the product's "?"
  element placed after the label, `defaultOn` the view of a browser with no stored choice (false: simple). The switch
  (`div.nav-advanced`: a `label` with the text `shellAdvanced`, default "Tryb zaawansowany", the "?" and an
  `input[type=checkbox][role=switch]` marked `data-no-lock`) is the last row of the side navigation (input id
  `shell-advanced`) and of the "Więcej" sheet (`shell-advanced-sheet`); with the hook the tab bar has "Więcej" also
  without a `more` entry. The choice is kept per browser in `localStorage` (`advanced`: `1` on, `0` off) and changes
  nothing on the device: no request, no restart. A change sets class `advanced` on `<html>` and both switches,
  re-checks the login bar and re-reads the sections, so an advanced section on show is left for the first entry. A
  product rule that must differ by the view (e.g. a grid without its advanced columns) keys on `html.advanced`.
  Without the hook nothing changes: no switch, and `<html>` carries `advanced` from the start of the shell.
- Reserved hash `#content` (0.10.1): the skip link `href="#content"` focuses `main#content`; the section on show
  stays (no section may have the id `content`).

- Entry: `id` (`^[a-z][a-z0-9-]*$`, unique, has a `<section data-section="id">`), `label` (header title and nav text),
  `labelWide` (optional, 0.10.2: a string or a getter; the side-navigation text and, from 960 px, the header title,
  which follows the window across 960 px; the tab bar and its sheet always show `label`), `icon` (a key of
  `SHELL_ICONS`), `place` `tab` or `more` (since 0.35.0 also a getter, re-read by `refreshSections()`), `session` (the
  section is a change page: the product marks its controls, 12.4), `shown()` (optional; false hides the entry, e.g. an
  absent board feature), `advanced` (optional, 0.22.0; true hides the entry while the advanced view is off), `group`
  (optional, 0.35.0; see navigation groups).
- Limit: at most 4 `tab` entries (`SHELL_MAX_TABS`); a bad table throws (static `place` and `group`). A getter is
  checked when read at each render: a bad `place` is logged and counts as `more`; shown `tab` entries above the limit
  are logged and shown as `more`. Tab bar: the shown `tab` entries plus
  "Więcej" when a `more` entry is shown; side navigation: `tab` entries, a legend (text `shellNavRest`, default
  "Ustawienia i diagnostyka", 0.10.2; the product sets its own with `setPageTexts`), the `more` entries; the tab bar
  and its sheet keep "Więcej".
- Hash `#id` or `#id/extra`: `id` picks the section, `extra` (everything after the first `/`) goes to
  `onShow(id, prev, extra)` and stays in the address; an unknown or empty hash shows the first shown entry
  (`history.replaceState`). The header title follows the section; on a section change (not the first route after
  load, so the first Tab reaches the skip link, 0.10.2) the focus goes to its first `h1`/`h2`, marked
  `data-shell-focus` so no ring is drawn on it.
- `activeTab` (`util.js`) is set to the id of the section on show, so the shared pages poll only while theirs is on
  show; the product no longer sets it.
- Hooks (each optional): `beforeLeave(from, to)` → bool or Promise (false keeps the section and the address),
  `onShow(id, prev, extra)` (since 0.10.6 a throwing or rejecting `beforeLeave` counts as false and is logged to
  the console, R04-31), `login(password)` → Promise<bool> (the shared login, 4.1), `logout()`, `lockBar()` →
  `{title, text, help}` (the login bar, 0.11.0), `advancedMode()` → `{help, helpButton, defaultOn}` (the advanced
  view, 0.22.0), `navGroups()` → `[{id, label, open}]` (navigation groups, 0.35.0).

### 12.4 Session lock (one mode, op. 2026-11-07)

Override of `web-auth.md` §Interface ("disabled with the reason"), dated op. 2026-11-07: change controls stay enabled.
A tap on a control inside `.needs-auth` or `[data-needs-auth]` without a session is stopped (capture phase), the login
sheet opens (password only, error inside) and after a successful login the same control gets the tap once (a text
field gets the focus); cancel or a refused login runs nothing. Since 0.10.6 (R04-04) a text field inside the locked
area takes the focus without a session (Tab through the form opens no sheet; reading keys Tab, Escape, arrows, Home,
End, PageUp, PageDown and modifiers pass); a changing key is stopped and opens the login sheet with the field as its
opener: cancel gives the focus back to the field, a successful login leaves it there (0.10.1–0.10.5 stopped
`focusin` too and blurred the field). Never stopped: a control inside `.everyday` (household
operation, 4.1 Everyday) and, since 0.10.1, a control marked `[data-no-lock]` or `.no-lock` that changes nothing
(help, show/hide, copy). The server still refuses a change without a session (401). Since 0.10.2 the sheet names
the reason: `data-auth-reason` of the control or its locked area, else the default per control kind (12.3).

### 12.5 Components, breakpoint, touch

| Class | Parts and states |
|---|---|
| `button` | secondary by default (filled `--button`, weight 750, 0.13.0); `.primary`, `.danger` (filled `--danger`, 0.13.0), `.quiet`; hover, focus ring, active, `:disabled` |
| `.button` | a link or file-picker `label` drawn as `button` (0.10.2); ring on the label for its focused input |
| `h2` | base 15 px (`--fs-body`), weight 650, margin `--s2` below (0.10.2, as before 0.10.0); dialogs keep theirs |
| switch | `input[type=checkbox][role=switch]` 44 x 28 px (51 x 31 px in Kryształ, 0.37.0), round track and knob in every theme (0.37.0), hit area 62 x 46 px on touch; checked, disabled |
| `.fault-card` | fault surface (0.35.0, opt-in, alone or with `.card`): `--fault-fill` background, 1 px `--fault-wash` border, its `h2`/`h3` (or `.section-heading h2`) in `--fault-ink` |
| `.card` | section card on `--housing-fill`, 1 px `--rule`, radius `--r-panel`, shadow `--card-shadow` (0.13.0), padding `--pad` (a card with a title band keeps it); `h2`/`h3` first child |
| `.page-head` | top of a section above its cards (0.13.0): optional `p.eyebrow` (12 px uppercase accent), `h1` (`--fs-page` from 960 px, `--fs-head` below), optional `p.lead` (`--ink-3`), optional `.actions` at the right end; wraps |
| shell | `#shell-head` on `--head-fill` with a 14 px blur, `--header-h` 70 px from 960 px (52 px below); `#shell-nav` links 44 px, current link on `--nav-current` with an inset 3 px `--signal` rule; `.nav-legend` 12 px uppercase 800 (0.13.0) |
| `.list-row` | full-width `button` (`.row-name`, `.row-id`) opening a sheet, `.row-switch` 44 x 44 px area |
| `.row` | button row of dialogs and forms (not a list row) |
| `.search` | `searchField()`: label with icon, `type=search` field, `.search-clear` shown only with text |
| `.chips` | `button[aria-pressed]` with `.count` (a pill; inverted accent on a pressed chip, 0.12.0); one scrolling line on the phone, wrapped from 960 px |
| card title band | `.card > h2:first-child`, `.card > .section-heading:first-child`, `.card > .mem-head:first-child` (0.12.0): `--band` across the full card width, 1 px `--rule` below, `--gap` before the content (0.13.1), title `--fs-title` 650 (memory cards 15 px) |
| `.section-heading` | card title block (0.12.0): `h2`, optional `p` lead (13 px `--ink-3`), optional actions at the right end; wraps |
| `details.help-card` | "Jak to działa" (0.12.0): `<details class="card help-card">`, closed by default, last block of a page; `summary` = title band with a chevron before the text (turns when open), a heading inside takes its type |
| `thead th` | table head band on `--well`, labels at the bottom (0.12.0, base rule) |
| `.field` | label (12 px, weight 750, `--ink-2`, 0.13.0), control, `.hint`, `.msg.err`; control with `aria-describedby`, `aria-invalid` on error |
| `.wide-only` / `.narrow-only` | shown only from 960 px / only below 960 px (0.10.2) |
| `.savebar` | `saveBar()`: sticky above the tab bar, `.savebar-text`, `-detail`, `-status`, help, Cancel / Save |
| `.lockbar` | login bar (0.11.0): sticky above the tab bar, panel gradient, 1 px rule, radius 14 px, amber top line |
| `button.busy` | a spinner before the text (0.11.0); a busy `.primary` keeps its colour, dimmed |
| `dialog.sheet` | bottom sheet below 960 px (max 90 dvh, scrolls inside), centred 520 px dialog from 960 px |
| `.notify-*` | notifier page (0.44.0): `.notify-grid`, `.notify-notice`, `.notify-path(-row)`, `.notify-scroll`, `.notify-tbl`, `.notify-actions`, `.notify-windows`/`-window-item`, `.notify-sev` (one card per severity below 960 px, labels from `data-label`), `.notify-tabs` (sub-tabs, 0.48.0; `.notify-filter` removed), `.notify-empty`, `.notify-recipient-line` |
| `.toasts` | above the tab bar below 960 px, bottom right from 960 px; `.toast` (`--toast-ok-ink` on `--toast-ok`, 0.13.0), `.toast.err` (`--fault-ink` on `--fault-wash`); tap closes it (0.10.6) |

`ask()` of `util.js` is serial (0.10.6, R04-14): a call made while `#dlg` is open is filled and shown only after the
open one closed; each call resolves with its own answer. Its OK button reads the `ok` option; without it page
text `askConfirm` („Potwierdź”), or `askClose` („Zamknij”) when `cancel: false` (0.37.0; before: a generic „OK”), so
a product passes `ok` or replaces these two texts with `setPageTexts()`. A tap on a toast closes it and reaches nothing under it;
below 960 px a pending save bar lifts the toast stack above it (`html.savebar-shown`, `--savebar-h` set by
`saveBar()`, 0.10.6, R04-39).

Breakpoint 960 px: below it the phone layout (tab bar, sheet at the bottom), from it the desktop layout (side
navigation `--nav-w`, content at most `--content-max`). Touch targets at least 44 x 44 px (`--control-h` 44 px, 34 px
under `pointer: fine`). The rules of what the shared scripts generate stay here too: `.msg`, `.sr-only`, `.drop*`,
`.progress`, `.log*`, `#log-find`, `dialog`, `#dlg-body`, `.dlg-confirm`, `.toasts`, `.toast`, `.mem-*`,
`details.mem-fold`, `#mem-sram`, `#mem-psram`, `#mem-stacks`, `#mem-flash`.

### 12.6 Tokens

Defined by espPlatform; a product defines none and only reads them (`test_platform_css.py` holds this list against the
file). Dark values on `:root` (default), light colour values under `:root[data-theme="light"]`; the themes of the
theme sheet (0.36.0) under `:root[data-theme="graphite"]` and `:root[data-theme="ink"]`, and Kryształ (0.37.0) under
`:root[data-theme="crystal"]` (its header fill turns solid without `backdrop-filter` and under
`prefers-reduced-transparency`), each with every dark colour
token, after the calm block so they win over it, with their decoration rules last in the file (tokens and the
keywords `transparent`, `currentColor`, `CanvasText` only). Panel never sets these `data-theme` values, so neither block
matches there; `--font-head`, `--font-figures` and the transparent `:focus-visible` outline (a ring under forced colours)
apply to both:

| Group | Tokens |
|---|---|
| Surfaces | `--bg`, `--plate` (alias of `--bg`), `--backdrop`, `--housing`, `--housing-fill`, `--cover`, `--well`, `--nav`, `--nav-current`, `--head-fill`, `--band`, `--scrim` |
| Buttons and toasts | `--button`, `--button-rule`, `--button-ink`, `--danger`, `--danger-rule`, `--danger-ink`, `--toast-ok`, `--toast-ok-rule`, `--toast-ok-ink` |
| Text | `--ink`, `--ink-2`, `--ink-3`, `--ink-4`, `--ok-ink`, `--warn-ink`, `--fault-ink`, `--on-fault`, `--on-signal` |
| Rules | `--rule-soft`, `--rule`, `--rule-strong` |
| Accent | `--signal`, `--signal-hover`, `--signal-wash`, `--focus-ring` |
| State | `--led-ok`, `--led-warn`, `--led-fault`, `--ok-wash`, `--warn-wash`, `--fault-wash`, `--fault-fill` (0.35.0: the fault surface gradient of `--fault-wash` into `--bg`) |
| Log console | `--console`, `--console-ink`, `--console-dim`, `--console-err`, `--console-warn`, `--console-info`, `--console-hover` |
| Type | `--font`, `--mono`, `--font-head`, `--font-figures` (0.36.0: faces of headings and figures, `--font` by default), `--fs-legend`, `--fs-small`, `--fs-body`, `--fs-title`, `--fs-head`, `--fs-display`, `--fs-page` |
| Space and density | `--s1`, `--s2`, `--s3`, `--s4`, `--s5`, `--s6`, `--s7`, `--pad`, `--gap`, `--row-pad` |
| Shape and motion | `--r-control`, `--r-panel`, `--r-dialog`, `--r-chip`, `--r-tag` (0.36.0: a product's tag, pill by default), `--lift`, `--card-shadow`, `--head-blur` (0.36.0: blur under the header fill), `--switch-on` (0.37.0: track of a switch that is on, `--signal` by default), `--seg-lift` (0.37.0: shadow of the chosen chip as a segment, `none` by default), `--knob-lift` (0.37.0: shadow of the switch knob, `none` by default), `--brush-h`, `--brush-v` (0.36.0: brush stroke masks, only in the ink theme), `--brush-h2`, `--brush-h3`, `--brush-v2`, `--brush-v3` (0.37.0: more stroke masks for the ink frames), `--brush-line`, `--brush-box` (0.37.0: the same work drawn in ink for backgrounds and border images, ink theme only), `--t-fast`, `--ease` |
| Role weights and case (0.36.0) | `--fw-label`, `--fw-nav`, `--fw-brand`, `--fw-brand-wide`, `--fw-page`, `--fw-eyebrow`, `--th-case` |
| Controls, shell | `--control-h`, `--bar-h`, `--savebar-h`, `--header-h`, `--shell-head-h`, `--safe-b`, `--nav-w`, `--content-max` |

Weights in the calm look (0.37.0 note, no default change): under `:root[data-look="calm"]` the role weights come
from the `--fw-*` tokens with their calm values (`--fw-label` 550, Kryształ 500); a product that binds its own
labels to a weight reads `--fw-label` only there, or overrides its labels under that selector. Without the attribute
the default `--fw-label` 750 (Panel) is heavier than a product's own 600/650 labels, so a product must not bind them
to it. `.log .lv` reads `--fw-label` in the calm look (0.37.0); without it the weight stays 700.

`--shell-head-h` (0.10.2) is the real height of `#shell-head`, kept by `shell.js` at the start and on every resize
(below 560 px the header has two rows when the product has `.head-extra`); a product's sticky element under the
header uses `top: var(--shell-head-h)`, never `--header-h` (the one-row design value).

Classes the scripts generate that stay the product's to style: `facts`, `hint`, `mono`, `num`, `tag`, `set`,
`warn-ink`. Rules that rely on a pair of tokens: `.toast` paints `--toast-ok-ink` on `--toast-ok` (0.13.0); `.log` paints on `--console`
(dark in both themes). `.mem-page` with the four `#mem-*` cards uses `grid-template-areas` from 1000 px; the product
sets `display: grid` and the columns. `.toasts` has `z-index: 50`, above the tab bar (30) and the header (20).

### 12.7 What changes for a product (migration to 0.10.0)

- Delete its own tokens, base element rules (`html`, `body`, `a`, `button`, fields, focus, switch, reduced motion)
  and every rule of a shell or shared component; keep only product components.
- Replace its viewport line with the one of 12.1 (a desktop-only `width=1280` and `body { min-width }` go) and its
  theme script with the dark-default one; drop its own design record for `web/design.md`.
- Build the skeleton of 12.2; delete its drawer, side column, menu button and own tab or hash routing; declare its
  sections with `defineSections()`, call `setAccess()` after each `GET /api/auth`.
- Delete its own session lock (disabled controls with a reason); mark change controls `.needs-auth` /
  `data-needs-auth`, household controls `.everyday`.
- Use `.card`, `.list-row`, `.search`, `.chips`, `.field`, `.savebar` and `openSheet()` instead of own versions.
- Texts: `setPageTexts()` for another language (4.4, keys `shell*`); its own texts stay in its page script.

Adopting 0.10.1: help, show/hide and copy controls inside a locked area get `data-no-lock` (not `.everyday`); drop
an own `[hidden] { display: none !important }` rule and an own `.md` filter of the page bundler; nav count badges
through `setBadge(id, n)`; header content in `.head-extra`; an own 401 handling of state changes can go (the shared
`request()` opens the login and retries once).

Adopting 0.10.2: the `login` hook returns `loginError(e)` from its catch (or its own text) instead of `false`; a
locked control that needs its own reason gets `data-auth-reason`; the desktop legend text via `setPageTexts({
shellNavRest })` when the default does not fit; sticky product bars use `top: var(--shell-head-h)`; the product's own
save bars move to `saveBar({form})` with `setDirty(on, {changed, restart})` and drop their own wrap rules; a
desktop-only section name ("Zasoby") goes into `labelWide` (a product getter for it goes) and per-view content uses
`.wide-only` / `.narrow-only`; own `h2` size and `.button` rules go; the access word is "Administrator"
(`shellLoggedIn`); a product page check that looked for "SmartPanela" in `util.js` drops it.

Adopting 0.10.3: a save bar whose change needs a restart passes `restart: true` and drops its own "Zapisz i uruchom
ponownie" button text; a bar without Cancel omits `onCancel`; a help button next to the bar goes into `help`; an own
save-result line under the form moves to `status: true` + `setStatus()` (with `stickyWhenDirty` when the bar should
rest at the end of its section); the "pending" check reads `bar.el.classList.contains('dirty')` instead of
`!bar.el.hidden` when `status` is on.

Adopting 0.11.0 (all optional, nothing breaks without it): a product that wants the login bar passes the hook
`lockBar: () => ({title, text, help})` to `defineSections()` and calls `refreshLockBar()` after it draws or redraws a
section; its own login banner goes; another language sets `shellLoggingIn` with `setPageTexts()`. The status reply
may show the new `cores[].avg_permille` / `avg_covered_s` (18), the TF-Bus rows `latency_max_hour_us`, `timed_hour`,
`fast_hour` (20) and `net::Status::dhcp` (7).

Adopting 0.12.0 (op. 2026-11-11; nothing breaks without it, but the look of existing markup changes, see
`web/design.md`): the product deletes its own rules for a card title (`.section-heading` border, padding and margin),
a table head background, a "Jak to działa" card and a chip count, and uses the shared components; a card with a title
band keeps the padding `--pad`; a product `.count` rule no longer reaches `.chips` badges. Every page's explanation
goes into one `<details class="card help-card">` as its last block. Clock: put `web::fill_time_status()` into the
status reply, register `web::register_time()` (+ `kTimeRoutes`) where the page offers "sync now", and add the page
text `logUptimeNote` to its language files (another language sets it with `setPageTexts()`).

Adopting 0.13.0 (look of the bridge product line, no API change; nothing breaks, but the look of existing markup
changes, see `web/design.md`): radii 8 / 14 px, `--pad` 16 px (24 px from 760 px), `--gap` 16 px, header 70 px from
960 px, side navigation 250 px, content column 1240 px; filled secondary and danger buttons, success toast on
`--toast-ok`, cards with a gradient fill and a resting shadow. The product deletes its own rules that the platform now
holds and checks its components that relied on the 10 px panel radius, the 12 px gap or the outline danger button; a
page that wants a page title above its cards uses `.page-head`. Sticky product bars keep `top: var(--shell-head-h)`.

Adopting 0.13.1 (look only): the card title band and the help card summary are on `--band` (dark `--cover`, light
`--well`) with a 1 px `--rule` and `--gap` before the content; a product rule that set its own band colour goes.

Adopting 0.22.0 (advanced view, opt-in): a product that passes no `advancedMode` hook sees no change. One that
wants the switch passes the hook, marks its advanced sections (`advanced: true`) and elements (`data-advanced`), gives
`shellAdvanced` in its page languages. A `data-advanced` element is hidden until the shell starts, so nothing
advanced flashes while the page loads.

Adopting 0.35.0 (opt-in, nothing changes without it): a product that wants collapsible navigation groups passes the
hook `navGroups`, gives its entries `group`, and may make `place` or `group` a getter that changes with its state
(then calls `refreshSections()`); `shellNavRest` is no longer shown with the hook. A "needs attention" mark without a
count is `setBadge(id, true)`; the product gives `shellBadgeFlag` in its page languages. A block that reports a
fault may take `.fault-card` (fill `--fault-fill`) instead of its own fault gradient.

### 12.8 A consumer that serves only the page (0.13.0)

A consumer without the firmware (a service that serves the device page itself) takes the tree at a tag and serves only
`web/`: `platform.css`, `js/util.js`, `js/shell.js`, and `js/push.js`, `js/log.js`, `js/ota.js`, `js/memory.js` only
for the sections it declares. It keeps the skeleton of 12.2, the load order of 12.1 and the hooks of 12.3; none of
`src/`, `lib/` or the build scripts applies to it.

API routes the shared scripts call by themselves (everything else the product's page calls through `request()`):

| Script | Routes |
|---|---|
| `util.js` | none (`request()` and `api()` only send what the caller names; a 401 opens the login and retries once) |
| `shell.js` | none (login and logout run through the product's `login` and `logout` hooks) |
| `push.js` | `GET /api/ws` (WebSocket, 16), only when the page calls it |
| `log.js` | `GET /api/logs?since=` while its section is shown (4.3) |
| `ota.js` | `POST /api/ota` (with the product's query, `otaProduct.query`), `POST /api/ota/assets` when the page has that form (4.2) |
| `memory.js` | `GET /api/memory` while its section is shown |

The shared pages of firmware upload, memory and log are used only when the product declares their sections; a
consumer that declares none of them answers none of their routes.

## 13. Known limits of this version

Product names remain in comments, logs and a few identifiers of the shared code
(`scripts/build/platform_clean_baseline.txt`): the list may only shrink. Since 0.9.19 (op. 2026-11-03) a product
name is the bus vendor's trademark (names file), a consuming product's name or a fact of the operator's environment
(addresses outside the documentation ranges, his domains); technical and industry names (TF-Bus, CLU, SmartPanel, 1-Wire, OM, Modbus,
Lua, LVGL, telnet, TFTP) are no product names and are allowed everywhere. Names with effect on an image: the marker
`#FW:TOUCH-PANEL:` (`lib/web/stream_scan`), `portal_reg::kDescription`, the AP SSID comment. Since 0.9.24 the trademark
word reaches no image from this tree (op. 2026-11-05): the VFS mount point is `/fs` (`src/core/fs/fs.cpp`; not stored, the
files stay where they are) and the marker reader no longer takes the vendor-named prefix of images up to 0.3.5.

## 14. CPU clock (optional)

`cpu_clock::set(cpu_clock::Mode)` in `src/core/cpu_clock.h` with the values `Mhz80`, `Mhz160`, `Mhz240` and `Auto`
(`lib/core/core_cpu_clock`); `true` when accepted, a failure is logged.

- Needs `CONFIG_PM_ENABLE`, so package `esp32-3.3.8-h-panel.3` or later. On a package without it (`.1`) the tree still compiles
  and the function refuses: it changes nothing, returns `false` and logs one warning per call.
- No call = no change: the product stays at its fixed start-up clock. The platform adds no settings field and no
  web control; a product may offer its own clock setting and applies it only through `cpu_clock::set` (confirmed
  2026-11-02).
- Fixed clock: `#include "core/cpu_clock.h"`, then for example `cpu_clock::set(cpu_clock::Mode::Mhz240);` once in the
  product's `setup()`, after `applog::init()` (a refusal is logged) and before `net::start()`. The value is then a
  constant of the product (`cfg` of its `app_config.h`).
- Every clock change goes through it. `setCpuFrequencyMhz` is forbidden (`check_targets.py`): it writes the clock past
  the power management tables, and the next mode switch sets the table value (`esp_pm/pm_impl.c:688-689`).
- `Auto` = ESP-IDF dynamic frequency scaling, 80-240 MHz, no light sleep, no own load logic. Tested only on esp32s3. The
  value is allowed on classic ESP32 (op. 2026-11-01), where 80 to 240 MHz relocks the PLL
  (`esp_hw_support/port/esp32/rtc_clk.c:605-607`) and the Wi-Fi lock holds 240 MHz while the radio is awake
  (`esp_pm/pm_impl.c:475-479`, `esp_wifi/src/wifi_init.c:472`).
- `getCpuFrequencyMhz` is the clock of the moment; under `Auto` it is not a mode.
- Automatic light sleep (optional, since 0.62.0): `cpu_clock::set_light_sleep(bool)`, default off; `true` when
  accepted. On: `esp_pm_configure` with `light_sleep_enable` and the clock range in effect (the last accepted mode,
  else the start-up clock on both ends, so the switch alone never changes the clock); `set()` keeps the switch. While
  on, the net task keeps the station in modem sleep (`WIFI_PS_MIN_MODEM`), which light sleep needs; the configuration
  AP still keeps the radio awake. `cpu_clock::light_sleep()` reads the switch.
  - Refused (`false`, logged, nothing changes) on a board with an Ethernet interface (`board::kNetOffer.eth`): the
    RMII EMAC holds an APB power management lock while it runs (`esp_eth/src/mac/esp_eth_mac_esp.c:715`), so the chip
    never sleeps; a W5500 board is not checked, so it is refused too. Also refused on a package without
    `CONFIG_FREERTOS_USE_TICKLESS_IDLE` (`esp_pm_configure` answers `NOT_SUPPORTED`); `esp32-3.3.8-h-panel.8` has it.
  - Not tested on hardware. A sleeping chip answers network requests up to one DTIM interval later, and a peripheral
    that needs a clock (UART, LEDC, RMT, an RGB display) needs its own power management lock; the product decides
    whether its board can sleep.
- The time spent at each clock since boot is in the `"clock"` object of the CPU load reply (section 18, since
  0.17.0).

## 15. Revalidated JSON replies (optional, since 0.9.6)

Every JSON reply of the shared code goes out with `Cache-Control: no-store`, and so does a product's reply unless it
asks otherwise. A product may mark one reply that rarely changes as kept by the browser and revalidated by its ETag.
The ETag is the product's: it computes the value (for example a hash or a generation counter of the data, in quotes)
and keeps it valid until the reply is sent.

- `web::send_json(req, status, doc, etag)`, `web::send_json_text(req, status, text, len, etag)` and
  `web::JsonReply(req, status, etag)` take an optional `const char *etag` (`src/web/http_util.h`,
  `src/web/json_reply.h`). `nullptr`, the default, keeps `no-store` and no ETag header, so a reply without it is
  byte-identical to 0.9.5. With an entity tag (`"3f2a"` or `W/"3f2a"`, quotes included) the reply gets
  `Cache-Control: no-cache` and `ETag: <etag>`; the other headers stay. httpd keeps the pointer until the send: the
  buffer must outlive `send_json()` or `JsonReply::finish()`. A reply that fails (500) or an error from
  `send_error()` never carries it.
- `web::etag_matches(req, etag)`: `true` when the request's `If-None-Match` matches (`lib/web/etag_match`, RFC 9110
  weak comparison, `*`, comma list). The header is read into `etag_match::kHeaderBytes` (128) on the stack; a longer,
  missing or malformed one is `false`, so the full reply goes out, never an error.
- `web::send_not_modified(req, etag)`: `304 Not Modified`, no body, with the headers of the revalidated reply (JSON
  type, `X-Frame-Options`, `nosniff`, `Cache-Control: no-cache`, the ETag). A reply with an ETag sets 4 headers of its
  own, within httpd's default `max_resp_headers` of 8.
- Handler pattern: build the ETag, then `if (web::etag_matches(req, etag)) return web::send_not_modified(req, etag);`,
  else build and send the reply with the same `etag`. Reads of the data for the ETag are the product's; the 304 path
  should skip building the document.
- Page side: `request()` and `api()` of `web/js/util.js` take `cache` (the fetch() mode, default `'no-store'`). A read
  of a revalidated reply passes `cache: 'no-cache'`: the browser sends `If-None-Match` itself and turns a 304 into the
  kept reply. Without it the browser never keeps the reply.

## 16. Status push over a WebSocket (optional, since 0.9.7)

The device pushes the product's GET /api/status document to the page instead of the page polling it; polling stays the
fallback. A product that supplies nothing has the push off: no route, no client, none of its code linked (every call of
`web/ws_push.h` sits under `if constexpr (web::kWsPush.enabled)`), and it builds unchanged.

What the product supplies to switch it on:

- `web/ws_product.h`: includes `web/ws_push_config.h` and defines `inline constexpr web::WsPushConfig web::kWsPush{...}`
  and `inline bool web::ws_push_enabled()` (or declares it and defines it in a `.cpp`). `web/ws_push.h` includes it when
  it exists (`__has_include`). The fields, all compile-time constants of the product (the first product takes them from `cfg::`):

  | Field | Meaning | First product |
  |---|---|---|
  | `enabled` | the push exists in this image; false leaves its code out | `board::kFeatures.ws_push` (full and tfbus) |
  | `push_interval_ms` | time between two pushes while a client is connected | 2000 |
  | `max_clients` | cap of connected clients | 2 |
  | `max_payload_bytes` | largest pushed document; a larger one is not pushed (logged once) | 32768 |
  | `ping_ms` | a client silent this long since its last frame gets a ping | 20000 |
  | `timeout_ms` | a client silent this long is dropped (above `ping_ms`) | 60000 |

  A `static_assert` checks `ws_push::cap_fits(max_clients, cfg::kHttpMaxOpenSockets, cfg::kSocketPlan.http_clients_tftp)`:
  at least one client, two plain sessions left under the client limit and one under the file transfer window limit
  (a product with 12 / 11 client sockets may take 10), and the other fields above 0, `timeout_ms > ping_ms`.
- `bool web::ws_push_enabled()`: the run-time switch, read at every handshake and before every push. False refuses new
  clients and closes the connected ones at the next push; `web::ws_push_close_all()` (any task) closes them at once, for
  the product to call when its setting turns off. A product without a setting returns `true`.
- `void web::ws_push_status(web::JsonReply &r)`: writes the status document into `r`; the same builder as the product's
  GET /api/status (one source of the JSON, no copy). `r` is a capture reply (`JsonReply(JsonReply::Capture, label,
  cap)`): the section writes (`doc()`, `put()`, `open_*()`, `close()`, `put_member()`), never `finish()` or
  `abort()`. It runs in the web server task, like the GET handler.
- In `register_all_routes()`: `web::register_ws_push(server)` before `register_assets()`, under `if constexpr
  (web::kWsPush.enabled)`, and `web::kWsPushRoutes` (1) in `kRouteCount` under the same condition.
- In the application loop: `web::ws_push_step(millis())` every pass, under the same condition.
- On the page: `/js/push.js` loaded after `util.js`; the product's page script creates `createStatusPush({staleMs,
  onStatus, onLive, onDown})` and calls `resume()` after a successful poll on a device with the push; while `live()` it
  does not poll, `onLive` stops its poll timer, `onDown` polls at once, `stop()` while the page is hidden or another
  operation polls by itself. A page that does not know the push exists on the device (a product without it) never calls
  `resume()`, so no failed socket shows in the browser console. A product without the push may leave `push.js` out of
  its image.

Rules of the socket (`src/web/ws_push.cpp`, decisions in `lib/web/web_ws_push`):

- Route `GET /api/ws`, an open read like GET /api/status (no login). It is registered without the route trampoline: a
  client frame is no request (no state change count, no pacing, no session activity); its handler has its own watchdog
  guard.
- Handshake: the SDK answers 101 before the handler runs (`CONFIG_HTTPD_WS_PRE_HANDSHAKE_CB_SUPPORT` is not set in
  `esp32-3.3.8-h-panel.3`), so a refusal is a close frame and the session closes: code 1001 when the switch is off,
  1008 when `Origin` is missing, `null`, or not `http://<Host>` / `https://<Host>` of the request (case-insensitive) or
  `Sec-Fetch-Site` is `cross-site` / `same-site` (`captive::same_origin_request` with the Origin required: a browser
  always sends Origin with a WebSocket, and cannot add a header such as `X-Requested-With`), 1013 when every place is
  taken. Before that the Host must be one of the device's own names (section 4.1, DNS-rebinding guard, since 0.9.26),
  else a close 1008.
- Frames from a client: a ping is answered with a pong, a close with a close, data, continuation and pong frames only
  prove the client alive; nothing changes state. A frame with a payload above 125 bytes (the control frame size) closes
  the client with 1009.
- Push: the app loop queues a work item when a client joined, at the first push and then every `push_interval_ms`; the
  work item (web server task) checks the switch, pings each client silent for `ping_ms`, drops one silent for
  `timeout_ms`, builds the document once (only while a client is connected) and sends it as one text frame to each
  client. A client whose earlier frame still fills its send buffer, or that takes nothing within `cfg::kHttpSendTimeoutS`
  (the reply stall limit, below the watchdog), is dropped; the send writes the header and the payload in a loop over
  partial writes (`reply_send_whole()`), never through `httpd_ws_send_frame_async()`, which sends each part once and
  would corrupt the stream after a partial write. The watchdog guard of the work item is fed before every client.
- Sessions: a WebSocket session counts in the web client limit like any session. It is never closed by the overdue
  rule of idle and busy sessions, never chosen by the least-recently-used choice for a new session in the file transfer
  window, never closed for that window's limit, and it is moved to the top of the server's own LRU order whenever a
  session opens or a request ends, so the server's purge of a full table takes a plain session.
- Log: each kind of refused or dropped client and a failed build is logged once, a refusal kind again after a client
  was admitted, a drop kind again after a push reached every client; nothing is logged per push.

## 17. Wi-Fi reconnect by scan, roaming and scan times (since 0.9.8)

Ten new `cfg` constants in `app/app_config.h` (two more since 0.18.0), all required (the compiler names a missing
one). The fixture values keep
the behaviour of 0.9.7 and before: no reconnect by scan, no roaming, the old scan times.

| Constant | Type | Fixture | Meaning |
|---|---|---|---|
| `kWifiScanActiveMinMs` | `uint32_t` | 100 | shortest active dwell per channel (a silent channel); Arduino's default |
| `kWifiScanHomeDwellMs` | `uint8_t` | 30 | time back on the home channel between two channels while connected, 30-150 |
| `kWifiReconnectByScan` | `bool` | false | the net task reconnects through its own scan (below) |
| `kWifiReconnectBackoffMs` | `uint32_t` | 5000 | wait after the first failed attempt, doubled per failure |
| `kWifiConnectTimeoutMs` | `uint32_t` | 20000 | an attempt without a connection after this time has failed |
| `kWifiRoamEnabled` | `bool` | false | roaming; needs `kWifiReconnectByScan` (compile-time check) |
| `kWifiRoamThresholdDbm` | `int8_t` | -70 | weak: RSSI strictly below |
| `kWifiRoamHoldMs` | `uint32_t` | 30000 | weak this long before a roam scan |
| `kWifiRoamMarginDb` | `uint8_t` | 8 | a move needs a candidate stronger by at least this |
| `kWifiRoamMinIntervalMs` | `uint32_t` | 300000 | at most one roam scan (one move) per this time, not below the hold |
| `kWifiRoamPeriodicMs` | `uint32_t` | 0 | since 0.18.0: a roam scan also this long after link up or last scan; 0 off |
| `kWifiLinkLossRestartMs` | `uint32_t` | 0 | since 0.18.0: restart (`WifiLost`) after a link loss this long; 0 off |

Compile-time checks: home time 30-150 ms and dwell at most 1500 ms (ESP-IDF limits, `esp_wifi.h`), shortest dwell not
above `kWifiScanMsPerChannel`, backoff above 0 and at most `kWifiRetryPeriodMs`, threshold below 0; periodic scan 0 or
not below `kWifiRoamMinIntervalMs`; link loss restart 0 or not below `kWifiRetryPeriodMs`.

- Scans. The settings page scan (`/api/wifi/scan`) and the platform's own scans use one asynchronous ESP-IDF active scan
  of every channel (`net/link/wifi_scan.cpp`), dwell `kWifiScanActiveMinMs`..`kWifiScanMsPerChannel` per channel and
  `kWifiScanHomeDwellMs` on the home channel in between. Until 0.9.7 Arduino's `scanNetworks()` ran it with 100 ms,
  `kWifiScanMsPerChannel` and the ESP-IDF default of 30 ms, the fixture values. While connected the station is off its
  home channel for the dwell of each channel; a product whose access points drop the station during a scan can shorten
  the dwell and lengthen the home time. One scan at a time: a settings page scan asked for during an own scan starts
  after it. Since 0.32.0 (section 27) every radio scan has an owner (`survey page reconnect roam trial`) and logs
  `radio scan <owner> start (<max> ms per channel, home <home> ms)` and `radio scan <owner> end: <n> APs, <ms> ms,
  <ok|failed|aborted>`; the scan adds the station interface to the Wi-Fi mode and its end returns to the mode the
  drivers want. While the configuration AP runs (with `cfg::kApMapSize` above 0) the settings page scan never starts:
  the list comes from the AP map.
- `kWifiReconnectByScan` false: Arduino's automatic reconnect after a drop (only for the reasons of its list,
  `STA.cpp:57-84`; reason 34 `MISSING_ACKS` is not in it) and the retry every `kWifiRetryPeriodMs`, as before. A drop
  that Arduino does not retry is then tried again only `kWifiRetryPeriodMs` later.
- `kWifiReconnectByScan` true: Arduino's automatic reconnect is off. After a lost connection, a failed attempt
  (a disconnect with any reason but the station's own leave) or an attempt without a connection after
  `kWifiConnectTimeoutMs`, the net task scans every channel for the configured SSID and joins the strongest access
  point whose security fits (with a password WPA2-PSK or better, without one open or OWE) by its BSSID and channel. The
  first scan follows a lost connection at once; after failures the wait is `kWifiReconnectBackoffMs` * 2^(n-1), at most
  `kWifiRetryPeriodMs`; no scan while a client uses the configuration AP or the settings page scan runs. New network
  settings start over without a BSSID.
- `kWifiRoamEnabled` true: a connection with RSSI below `kWifiRoamThresholdDbm` for `kWifiRoamHoldMs` starts a roam scan
  of the SSID, at most one per `kWifiRoamMinIntervalMs`; the net task moves (`WiFi.begin` with BSSID and channel) when
  another access point is stronger than the current one by `kWifiRoamMarginDb` (current = its reading in the same scan,
  else the live RSSI). A move drops the connection for the time of a connect (seconds; the net task waits up to 1 s for
  the disconnect); a failed move continues as a reconnect by scan. No roam scan and no move while a web request is
  handled (`core/mem_busy`: every route, so also a firmware upload); a product's own critical work outside the web
  server is not seen.
- `kWifiRoamPeriodicMs` above 0 (since 0.18.0, needs `kWifiRoamEnabled`): a roam scan also runs this long after the
  link came up or after the last roam scan, weak signal or not, with the same move rule (margin) and the same busy
  guard. For networks with several access points per SSID: a station that joined a fair access point still finds a
  much stronger one (rule set 1.22.0, Wi-Fi station).
- `kWifiLinkLossRestartMs` above 0 (since 0.18.0, both reconnect modes): a station link down this long after it was up
  once since boot restarts the device with `RestartReason::WifiLost` (logged); a client on the configuration AP
  postpones it (the timer restarts while one is connected); a device that never joined stays in its configuration AP.
  Rescue mode refuses the restart (class `Other`).
- Logs: a periodic roam scan, the first reconnect scan of a series, the access points found and the strongest, "no
  access point found" once per series, a roam scan, a move, "no better access point" once per weak period.
- 802.11k/v (`rm_enabled`, `btm_enabled`) are not used: package `esp32-3.3.8-h-panel.3` is built without
  `CONFIG_ESP_WIFI_11KV_SUPPORT` / `CONFIG_WPA_11KV_SUPPORT` (and without MBO, 11r and the ESP-IDF roaming app); since
  `esp32-3.3.8-h-panel.8` with 11r (above), still without 11k/v, MBO and the roaming app.
- Run-time switch (since 0.62.0): `net::set_roaming(bool)` turns roaming on or off while running; it starts at
  `kWifiRoamEnabled`, so a product that never calls it keeps that value. `true` refused (returns `false`, nothing
  changes) without `kWifiReconnectByScan`. The net task follows within one period; off stops the roam scans and ends
  a weak period, a running roam scan still ends.
- 802.11r fast transition (since 0.62.0): `net::set_fast_transition(bool)`, default off. On, the next connect
  (reconnect, move, new settings) sets `ft_enabled` in the station config when roaming is on, the network has a password
  (ESP-IDF supports FT only with a pre-shared key) and the package has `CONFIG_ESP_WIFI_11R_SUPPORT`
  (`esp32-3.3.8-h-panel.8`); the connection in progress keeps its mode until then. With `ft_enabled` the station
  joins an access point that offers FT-PSK by FT-PSK; a move then stays the same call sequence (Arduino's disconnect,
  the BSSID and channel, connect), and the supplicant authenticates by FT only towards an access point of the same
  mobility domain as the last connection (`wpa_supplicant/src/rsn_supp/wpa.c`), otherwise by a full authentication as
  before; the own disconnect (reason 8) keeps the FT keys (`esp_wpa_main.c`). This is the order ESP-IDF's own BSS
  transition uses (`esp_common.c`, `wpa_supplicant_connect`). 802.11k/v stay off: a BTM request clears a pinned
  BSSID. Not tested on hardware (needs access points with 802.11r).
- Decisions live in `lib/net/net_wifi_roam` (native tests `test_net_wifi_roam`, `test_net_wifi_roam_switch`); the driver
  calls in `net/link/wifi_roam.cpp`, built with the feature `wifi`, net task only.

## 18. CPU load sampler (since 0.9.9)

The load of each core and of the busiest tasks from the FreeRTOS run-time counters, `src/core/cpu_load.h`. It came
from the first product unchanged in behaviour: one code for every product, the numbers are the product's.

What the product supplies:

- Five `cfg` constants in `app/app_config.h`, all required (the compiler names a missing one):

  | Constant | Type | Fixture and first product | Meaning |
  |---|---|---|---|
  | `kCpuLoadPeriodMs` | `uint32_t` | 2000 | time between two samples; a window is the time between two samples |
  | `kCpuLoadViewWindowMs` | `uint32_t` | 10000 | sampling runs only this long after the last `note_viewed()` |
  | `kCpuLoadMaxTasks` | `uint32_t` | 32 | capacity of the task table of one sample; more tasks = load not measured (logged once) |
  | `kCpuLoadPublishWaitMs` | `uint32_t` | 2 | wait for the result lock in the sample (esp_timer task); busy = this window not published |
  | `kCpuLoadSnapshotWaitMs` | `uint32_t` | 50 | wait for the result lock in `snapshot()`; busy = `read_ok` false |

- A call of `cpu_load::init()` once in `setup()`, before the web server starts. Without it nothing is sampled and
  every result is empty.
- `cpu_load::fill_cpu(JsonObject o, cpu_load::CoreLabel label = nullptr)` in its status reply builder: it marks the
  load as viewed and writes the object below. A product with a status cache or push also calls
  `cpu_load::note_viewed()` when it answers from the cache, so sampling keeps running while someone watches.
- Optional core label hook: `label` is a plain function `const char *(uint8_t core)` returning text that lives for the
  whole run (first product: "Rdzeń 0 – sieć", "Rdzeń 1 – ekran" with a display, else "Rdzeń 1 – CLU").
  Without it the rows of `cores` have no `label`.

The object (`lib/core/core_cpu_load`, native tests `test_core_cpu_load`):

```json
{"window_ms": 2003, "cores_permille": [87, 412],
 "cores": [{"core": 0, "label": "<hook>", "permille": 87}, {"core": 1, "label": "<hook>", "permille": 412}],
 "tasks": [{"name": "ui", "core": 1, "prio": 4, "permille": 301}, {"name": "loopTask", "core": -1, "prio": 1,
           "permille": 5}]}
```

Load averages (since 0.11.0, nothing for the product to add): each row of `cores` also carries
`"avg_permille": {"m1": n, "m15": n, "h1": n}` (the mean load of that core in per mille over the last 1 min, 15 min
and 1 h) and `"avg_covered_s"` (seconds the longest window covers: below 3600 during the first hour after start). A
second timer `cpu_avg` runs always, also while nobody views the load, every second (`kAvgPeriodMs` in `cpu_load.cpp`,
a platform value): it reads only the idle run-time counter of each core (`ulTaskGetIdleRunTimeCounterForCore()`,
present in `esp32-3.3.8-h-panel.3`; never `uxTaskGetSystemState()`, Z-200) and the `esp_timer` clock, and keeps per
core a ring of 60 one-minute idle shares (`lib/core/cpu_stats` `cpu_avg.h`, native tests `test_cpu_avg`). A window's
mean takes the current partial minute, then the complete minutes from the newest, the oldest cut to the part inside
the window; a window longer than the uptime covers the uptime. The counter differences are taken modulo the
counter width (32 bits in this SDK package, wrapping after about 71 min). The counter of an idle task that is
running at the moment counts up to its last switch: one second may show too high a load, but the error does not add
up over a window. The fields are present only while `cores` is (a valid window); before the first averages second
they are left out. Old fields unchanged. Memory: about 0.5 KB static (internal RAM), no allocation.

```json
{"core": 1, "label": "<hook>", "permille": 412, "avg_permille": {"m1": 398, "m15": 305, "h1": 290},
 "avg_covered_s": 3600}
```

Time per CPU clock (since 0.17.0, nothing for the product to add): on images with `CONFIG_PM_PROFILING` (esp32s3,
SDK package `esp32-3.3.8-h-panel.4` or later) `fill_cpu()` also writes `"clock"`: `since_ms` (sum of the mode times
since boot, ms) and `modes`, one row per power management mode in ESP-IDF order (`SLEEP` only with light sleep
enabled, then `APB_MIN`, `APB_MAX`, `CPU_MAX`) with `mode` (ESP-IDF name), `mhz` (CPU clock of that mode), `ms`
(time in it since boot) and `permille` (share of `since_ms`, computed from the times, not the printed percent; rounded
down). Rows with zero time are kept. Under a fixed clock (section 14) all time falls into one or two rows of the same
clock; under `Auto` the rows show how long the CPU ran at 80 and at 240 MHz.

Since 0.50.0 `"clock"` also has `locks`: one row per power management lock in the order ESP-IDF lists them (newest
lock first) with `name` (as the lock was created, at most 15 characters; `lock@0x…` for an unnamed lock), `type`
(`CPU_FREQ_MAX`, `APB_FREQ_MAX` or `NO_LIGHT_SLEEP`), `count` (takes not released: above 0 = held now), `taken` (times
taken since boot), `held_ms` (time held since boot, the current hold included) and `permille` (share of the time since
boot, rounded down, at most 1000). Under `Auto` a held `CPU_FREQ_MAX` lock keeps the CPU at its top clock, a held
`APB_FREQ_MAX` lock keeps the APB clock at its top; the rows show which lock holds the clock up. An empty table gives
`[]`; `locks` is absent when the lock table cannot be parsed (one warning per boot, tag `cpu`, reason "lock table not
read: …"), the rest of `"clock"` stays. Example row:

```json
{"name": "rtos0", "type": "CPU_FREQ_MAX", "count": 1, "taken": 90577, "held_ms": 95231, "permille": 90}
```

Source: the "Lock stats" and "Mode stats" tables that `esp_pm_dump_locks()` prints, read into a 4 KB buffer allocated
per call (PSRAM first, freed at once) and parsed by `lib/core/core_cpu_load` `pm_stats.h` (native tests
`test_core_pm_stats`, `test_core_pm_locks`). The object is absent on esp32 images (the package lacks the option), with
power management off, and when the text cannot be read or parsed (no memory, a text longer than the buffer, a changed
format): one warning per boot with the reason (tag `cpu`), no log on success. It is written also when the load itself is
`{}` or `{"busy": true}`. Cost per status reply: the call takes the PM lock list mutex and briefly the PM mode spinlock
(interrupts of the calling core masked for a copy of a few words) and prints about 1 KB through stdio (`fprintf` stack
in the calling task, not an ISR).

```json
"clock": {"since_ms": 1790122, "modes": [{"mode": "APB_MIN", "mhz": 80, "ms": 1234567, "permille": 689},
          {"mode": "APB_MAX", "mhz": 80, "ms": 98765, "permille": 55},
          {"mode": "CPU_MAX", "mhz": 240, "ms": 456789, "permille": 255}]}
```

`{"busy": true}` alone when the result lock stayed busy (not a zero load, the page keeps its last values); `{}` while no
window has ended, also on the first request after a pause. 1000 per mille = one whole core; core load = 1000 minus its
idle task's share; `tasks` at most 12 (`cpuload::kTopTasks`), by load descending (ties by task number), `core` -1 = no
affinity, `prio` = the priority at the sample, with priority inheritance.

Threads and memory: the sample runs in the esp_timer task (core 0, `CONFIG_ESP_TIMER_TASK_AFFINITY_CPU0` of the SDK
package) from a periodic timer `cpu_load` with `skip_unhandled_events`; `snapshot()`, `note_viewed()` and
`fill_cpu()` from any task (`note_viewed()` lock-free); the averages timer `cpu_avg` runs in the same esp_timer
task. The full task walk (`uxTaskGetSystemState()`) holds the kernel lock (about 2 ms, more with many tasks) and runs
only on the first sample of a viewing or when the task set changed;
otherwise the cached tasks are read one by one. The work buffers (`kCpuLoadMaxTasks` task states, names, two samples
and the loads, about 2.5 KB at 32 tasks) are allocated PSRAM first when sampling starts, listed on the memory page as
"cpu load work" of owner `cpu`, and freed when it pauses. No task, no watchdog entry. Logs (tag `cpu`): a new longest
walk or cached read at debug level, more tasks than the table once, no memory once, a timer that did not start.

## 19. Cross-product switch (since 0.9.13)

Rule (op. 2026-11-02, both products): when the other product is installed by OTA, the first boot after the switch
erases the previous product's data (NVS namespaces, files) in this tree's code and logs what was erased; an update
within one product keeps all data.

What the product supplies, in `core/product_switch_product.h` (namespace `product_switch`, constants only; this tree
holds no product name):

```cpp
#include "product_switch_decide.h"
namespace product_switch {
inline constexpr const char *kOwnId = "<own id>";                    // 1..31 characters, stable forever
inline constexpr const char *kPeerNamespaces[] = {"<ns>", ...};      // every NVS namespace of the other product
inline constexpr const char *kPeerPaths[] = {"/<path>", ...};        // every top-level LittleFS path it creates
inline constexpr Product kOthers[] = {{"<other id>", kPeerNamespaces, kPeerPaths}}; // at most 32 products
}
```

`product_switch::valid_products()` checks it at compile time: ids 1..31 characters and different from the own one and
from each other; namespaces 1..15 characters (NVS limit) and never `plat_id`; paths of the file system (no VFS mount
point), starting with `/`, not `/` itself, at most 32 characters, no `..` or `//`. Each product lists the other's
namespaces and paths; the two lists of a product pair must not share a namespace.

Call: `product_switch::check()` (`core/product_switch/product_switch.h`) once in `setup()`, after `core_fs::init()`
and before `boot_marker::check()`. NVS is initialised by the Arduino core before `setup()`.

Behaviour (decision in `lib/core/core_product_switch`, native tests `test_product_switch`). The shared tree owns the
NVS namespace `plat_id` with the string key `product`, the id of the running product:

| Stored id | Another product's namespace holds an entry | Action |
|---|---|---|
| ours | any | nothing |
| another product's | any | erase that product, then store our id |
| none, or an id no product has | yes | erase every product with an entry, then store our id |
| none, or an id no product has | no | store our id, erase nothing (first install, update from our own older version) |
| unreadable (NVS error other than "not found") | any | nothing; retried at the next boot |

Erase order per product: every NVS namespace (one with no entry is skipped, so it is not created; `nvs_open` +
`nvs_erase_all` + `nvs_commit`), then every path recursively (a missing path is fine; the storage not mounted is a
failure). Every step runs even after another failed. Our id is written only when every step succeeded, so a reset or a
failure midway repeats the erase at the next boot. The whole NVS partition is never erased (`nvs.net80211`, PHY data
stay).

Logs (tag `switch`): the switch, every erased namespace, every removed path with its entry count, every failure and the
end of the switch at error level, so the boot report shows them; the first stored id at info level; an unreadable id
as a warning.

Bounds: directory depth 8 below a listed path and 4096 removed entries per boot (`kMaxRemoveDepth`,
`kMaxRemoveEntries`); a bound reached is a failed step. The removal reopens a directory after each removed child and
feeds the watchdog (`supervisor::setup_checkpoint()`) per entry. Runs in loopTask, no task, no shared state.

Known limit: a product image older than this version neither reads nor writes the id. A switch to such an image keeps
the data of both products, and a switch back finds our own id and erases nothing.

Since 0.32.0 the net task reads the entry count of `nvs.net80211` once per boot for its diagnostics line (section
27); the namespace is still never erased or written by this tree (an erase was proposed and not taken, op.
2026-11-20: the cause of the AP stalls is unproven).

## 20. TF-Bus receiver (optional, since 0.9.19)

A passive receiver of the TF-Bus on an RS-485 transceiver: the bus analysis, a module monitor and the receive-only
UART. It came from the first product's passive sniffer (op. 2026-11-03: the analysis is one library of both products, no copies;
that product's capture files, catalogue and page stay its own). A product without it builds unchanged: nothing of it is
compiled or linked unless the product's feature table switches it on.

- Analysis, `lib/diag/diag_tfbus_analysis` (`tfbus_*.h`, namespace `diag_tfbus_analysis`): line facts (115200 8N1,
  character time, chunk end), frame end by length and XOR, request/reply tracker with the bus and module errors,
  module table (type, serial, counts, last reply), error log, and the `Analyzer` pipeline with up to `kMaxObservers`
  (4) observers.
- Monitor, `lib/diag/diag_tfbus_monitor` (`tfbus_monitor.h`, namespace `diag_tfbus_monitor`): an observer with the
  per-address reply windows and missed replies in buckets, retries, supply and last reply, a bus summary, the findings
  `ModuleSilent`, `ModuleNoReply`, `SupplyLow`, and the learned map with its JSON. Since 0.11.0 each `ModuleRow`
  also carries the reply times of its address over the window, counted like the summary's `latency_max_hour_us`:
  `latency_max_hour_us` (longest timed reply, µs; 0 = none timed), `timed_hour` (replies with an idle line before
  them, not `latency_bounded`) and `fast_hour` (replies in the same UART chunk as the request, `latency_bounded`:
  faster than the timing resolution, not timed). A page shows "< 1 ms" when `fast_hour` > 0 and `timed_hour` = 0.
  The three per-bucket arrays add 96 B per address (24 576 B per monitor).
- Receiver, `src/diag/tfbus_rx/` (namespace `diag::tfbus_rx`): `tfbus_hold.h` (header only) with `hold_receive(Pins)`,
  and `tfbus_rx.h` with the receive-only `Line`.
- DE fix check (since 0.9.25): the decision in `tfbus_defix.h` of `diag_tfbus_analysis` (`DeMeasure` low/high/
  not_checked, `de_refusal(declared, measure)` with `DeRefusal` none/not_declared/missing/not_checked, and their JSON
  names `de_measure_name()`, `de_refusal_name()`), and the read in `src/diag/tfbus_rx/tfbus_defix_read.h` (header
  only): `read_de_fix(pins, settle_us)` releases the DE hold, reads the pin with the internal pull-up after
  `settle_us` µs and holds DE low again; it returns `DeFixRead{measure, read_err, hold_err}` and logs nothing.

What the product supplies:

- Build: `lib_extra_dirs` adds `$PROJECT_DIR/platform/lib/diag`. A feature-table entry of the product switches it on
  for the envs that offer it, with `dirs` `platform/src/diag/tfbus_rx/` and `libs` `diag_tfbus_analysis` (and
  `diag_tfbus_monitor` when it uses the monitor); every other env lists those libraries in `lib_ignore` (unused code
  never on a board). `platform/src/diag/tfbus_rx/tfbus_hold.h` may go into the entry's `headers` when code outside the
  entry only holds the line. The libraries are found through the includes of the product's sources; a product that
  reaches them only through `tfbus_rx.h` names `diag_tfbus_analysis` in that env's `lib_deps` (section 1). The shared
  code reads no product feature flag and no `cfg` constant for it. Its headers are included by file name, so no
  library of the product may have a header of the same name (`tfbus_*.h` of the list above; the first product's link library
  keeps its own `tfbus_frame.h`, so the facts header here is `tfbus_facts.h`).
- Pins: `diag::tfbus_rx::Pins{uart, rx, de, tx}` from the product's board spec (UART unit and the roles of the
  transceiver's RX, DE and TX lines; `de` = `kNoPin` for a transceiver with automatic direction).
- Start order (section 10): on a board with the transceiver, `hold_receive(pins)` is the first call of `setup()`
  (before the log; DE driven low and its pad held, TX a plain GPIO), and again when the receiver starts, then with a
  log of a failure. The pad hold survives every reset of the digital core; only power-on, EN and the RTC resets clear
  it. A product's own code that transmits on the same transceiver releases the hold (`gpio_hold_dis`) before it drives
  DE, so a switch to that code stays usable.
- Sizes and waits: `diag::tfbus_rx::LineSpec{rx_ring_bytes, events, rx_full_threshold, event_wait_ms}`, passed to
  `Line::open()`, from the product's config constants (first product: 4096, 32, 64, 100 ms; its sniff env measured 0 FIFO
  overflows in 28 h at task priority 5 on core 1).
- Monitor limits: `diag_tfbus_monitor::Limits` from the product's config constants citing its decisions, with
  `static_assert(diag_tfbus_monitor::limits_valid(...))`; never a user setting.
- The task: the product's (its supervisor entry, spec, stack and loop); no list entry of section 2 is required.

Use, all in the product's one receive task:

- Analysis: `ErrorLog` and `Analyzer(log)` in PSRAM (about 6 KB and 10 KB); `add_observer()` once (its capture,
  the monitor); `start()` for a new run; `seed_module(addr, sn, hw)` for a map kept from an earlier run;
  `reset_analysis()` clears the results and keeps the module identities.
- Receiver: `Line::open(pins, spec, step)` (`step` names a failed call), then in the loop
  `Line::step(analyzer, access, t0_us)`: it waits for one UART event at most until the analysis deadline and at most
  `event_wait_ms`, hands bytes and line errors to the analysis through the product's `Access::run(Job &)` (which runs
  the job under the product's analysis lock, feeding the task's watchdog while it waits), then lets the analysis check
  its time-outs. Times are µs of `esp_timer` since `t0_us`. `drop_input()` before a new run; `close()` removes the
  driver (the hold stays).
- Reply windows: the analysis closes a reply window only up to the end of the last byte read while the UART still
  holds input (`Line::quiet()` false), so a reply that is in the driver is not reported missing when the task woke at
  the window end. A UART event read late (the task delayed) still carries the time it was read: keep the task's
  priority above the work that can delay it.
- Monitor: `Monitor(limits)` in PSRAM (about 70 KB since 0.11.0, 45 KB before), an observer of the analysis;
  `start(now)`; `tick(now, analyzer.modules())` once a second; `rows()`, `summary()`, `findings()` copied under the analysis lock;
  `take_map_change(table, map)` hands the learned map out on a change, the product rate-limits its file write
  (temp + rename) with `map_to_json()` and reads it back with `map_from_json()` (false: damaged, nothing changed).
- DE fix check: on a board whose transceiver DE pin can float high from power-on until the hold, the product keeps
  its own user texts and may keep its own declaration setting (the user states the pull-down from DE to GND on the
  MCU side is fitted); since 0.35.0 the setting is optional: a product may decide from the read alone by passing
  `declared` = true (`de_refusal(true, m)` allows only `Low`) and then shows no declaration. It calls `read_de_fix(pins, settle_us)` once at start-up before the receiver opens the line (`settle_us`
  a product config constant with its why-comment; first product: 100 µs against a ~10 kOhm pull-down), logs `read_err` and
  `hold_err`, keeps `measure`, and refuses every start of listening (user request and autostart) while
  `de_refusal(declared, measure)` is not `None`; it shows the read and the refusal (and the declaration, when it keeps
  one) by their JSON names in its status.
- Receive only: `check_targets.py` (`scripts/build/check_rx_only.py`) refuses in `src/diag/tfbus_rx/` every UART
  write, break, RTS, mode and line-inversion call, a TX ring in `uart_driver_install` and a TX pin in `uart_set_pin`.
  A product checks its own code that installs the same UART.

## 21. startupPortal registration switch (since 0.16.0, op. 2026-11-02)

The startupPortal self-registration (sections 7.1, 7.2, `src/net/startup_portal/`) is a compile-time feature, **off
by default**: an image released to the public has it off and its code not compiled in (op. 2026-11-02).

- Switch: the source-flag macro `PLATFORM_STARTUP_PORTAL`, read only through `build_switch::kStartupPortal`
  (`src/core/build_switch.h`, re-exported as `net::kStartupPortal`). Feature table entry `startup_portal` of
  `scripts/build/features_base.py` (`requires: ["build.PLATFORM_STARTUP_PORTAL"]`): without the flag the five
  `.cpp` files of `src/net/startup_portal/` are left out of the build, and every call into them sits under
  `if constexpr`. The library `net_portal_reg` stays in every build (its types and sizes are read by `net/net.h` and
  a product's settings; the linker drops its unused functions), so `lib_ignore` does not change.
- `check_targets.py` rejects `-DPLATFORM_STARTUP_PORTAL` with any value but `0` in a tracked ini file (env flags of
  `platformio.ini` and the `board.ini` files): a private build turns it on only from its own environment, for example
  `PLATFORMIO_BUILD_SRC_FLAGS="-DPLATFORM_STARTUP_PORTAL=1" pio run -e <env>` (PlatformIO appends this variable to the
  `build_src_flags` of every env, and `board_features.py` reads it from there).
- With the switch **off**: `net::portal_status()` is not defined (do not call it), the settings contract does not ask
  for `portal_enabled`, `portal_url`, `portal_token` (concept `settings_contract::PortalSettings`, checked only when the
  switch is on), and the hooks `net::portal_discovery_host()` / `net::portal_description()` and the `kPortal*`
  tuning constants are not read. Rule G6: the product leaves out its portal settings group (JSON read, validation,
  storage, form), its `/api/status` portal fields (`portalEnabled portalUrl portalTokenSet portalState portalHttp …`)
  and its web page part, each under `net::kStartupPortal`. The list entries `Portal` (task, stage `NetPortal`,
  socket service) and the bit `config_store::kChangedPortal` stay in the lists (shared code names them); a product may
  plan 0 portal sockets.
- With the switch **on**: unchanged behaviour of 0.15.0; the settings must meet `PortalSettings` and the socket plan
  must give the portal client a socket (both `static_assert`).
- To keep the portal in a private image: build with the environment variable above; keep the portal settings, status
  fields and page under `if constexpr (net::kStartupPortal)` so the same sources also build the public image.

## 22. Flash write counter (since 0.19.0, op. 2026-11-15)

Counts every flash write (NVS commit, file write, erase) per writer since boot, for a wear estimate and to match
writes with stalls. Header `src/core/flash_writes.h`, table logic `lib/core/core_flash_writes`.

- `flash_writes::note(const char *name, size_t bytes)`: the product calls it after each successful write at every
  write site of its own (settings store, files, keys), with the bytes written (0 for an erase or remove). `name` is
  free text of at most 15 characters with static storage (a literal, e.g. `"settings"`); the same name adds to one
  row. At most 12 writers (`flash_writes_table::kMaxWriters`); later ones count under `"other"` and set `full`.
- `flash_writes::fill(JsonObject)`: the product puts it into its status reply under a key of its choice,
  recommended `flash_writes`.
- `flash_writes::last_write(const char *&name, uint32_t &ms)`: name and `millis()` of the last counted write, for a
  stall report; false when none was counted or the lock stayed busy.
- Threads: all three from any task, never from an ISR. The table sits under a mutex; `note()` waits at most 1 ms and,
  when busy, counts the write in `lost` instead of blocking. Cost: about 320 B static RAM, a scan of at most 12 names
  per write.
- Writers of the platform: `boot_marker` (NVS marker, marker file), `product_switch` (product id, erased namespaces,
  removed paths), `fs_format` (LittleFS format at mount).
- JSON (counters saturate; `ops` uint32, `bytes` uint64, `last_ms` = `millis()` of the writer's last write; writers
  in first-write order; with the lock busy only `{"busy": true, "lost": n}`):

```json
{"total_bytes": 241, "total_ops": 3,
 "writers": [{"name": "settings", "ops": 2, "bytes": 240, "last_ms": 7000},
             {"name": "boot_marker", "ops": 1, "bytes": 1, "last_ms": 900}],
 "full": false, "lost": 0}
```

## 23. Direct MQTT sender (optional, since 0.25.0, op. 2026-11-18)

`net/mqtt_send/mqtt_send.h` (logic of the queue in `lib/net/mqtt_queue`, native tests `test_mqtt_queue`): a task of
its own writes QoS 0 publishes straight to the socket of the product's esp-mqtt client with `esp_mqtt_client_publish`.
Why: esp-mqtt sends queued messages (`esp_mqtt_client_enqueue`) one per turn of its loop, a turn waits up to
`CONFIG_MQTT_POLL_READ_TIMEOUT_MS` (1000 in the SDK package) for broker data, and a QoS 0 message older than
`OUTBOX_EXPIRED_TIMEOUT_MS` (30 s) is deleted. A product that queued its whole state got about 30 messages out and lost
the rest (seen 2026-11-18). Optional: a product that does not call `start()` gets no task and no memory.

- `bool start(const cfg::TaskSpec &spec, supervisor::Task task, supervisor::Stage stage, size_t queue_bytes)`: once,
  from the product's start. The product lists `task` in its `PLATFORM_TASKS` and the task's stack in its stack list;
  `spec.psram_stack` must be false (the task writes the socket). `PLATFORM_TASKS` holds up to 12 tasks since 0.25.0
  (RtcDiag layout 11, `core/supervisor/state.h`). The queue (`queue_bytes`) and two copy buffers
  (256 B topic, 4096 B payload) come from PSRAM where the board has it. false (logged) without memory or task.
- `bool bind(esp_mqtt_client_handle_t client, uint32_t wait_ms)`: the client the queue goes through; `nullptr` takes
  it away and waits at most `wait_ms` for a publish in progress: call it before `esp_mqtt_client_stop`/`destroy`, and
  destroy the client only after it returned true. Any change drops the waiting messages. Not from the client's event
  handler.
- `void set_connected(bool)`: from the client's event handler on `MQTT_EVENT_CONNECTED` / `DISCONNECTED`. While false
  nothing is sent and the queue is dropped; the product's state sync after the connect sends again.
- `bool post(topic, payload, retain)`: QoS 0 only (QoS 1 and the last will stay with the client's outbox); false when
  not started, not bound, not connected, a topic of 256 B or more, a payload over 4096 B or no room. Any task.
- `size_t pending_bytes()`: the product paces its sending by it (instead of `esp_mqtt_client_get_outbox_size`).
- `Counters counters()`: `sent`, `failed` (the client refused the publish, e.g. a socket error), `dropped` (refused by
  `post`).
- A publish blocks the sender for at most the client's network timeout (`network.timeout_ms`), which must stay below the
  task watchdog; the sender feeds the watchdog after every message and every `cfg::kTaskAliveMs / 2` while idle.

## 24. AP client log (since 0.26.0, op. 2026-11-20)

While the configuration AP runs, the net module logs every client attempt (`src/net/link/wifi_ap_log.cpp`, decisions in
`lib/net/net_ap_log`, native tests `test_net_ap_log`). Nothing for a product to supply: no hook, no `cfg::` name.

- AP start line, the password state first (warning): `configuration AP '<ssid>' started WITH password (AP secret),
  ch <n>, http://<ip>` or `configuration AP '<ssid>' started WITHOUT password (open), ch <n>, http://<ip>`; never the
  passphrase. `ch <n>` (since 0.29.0) is the channel the radio runs on after the start (the station's while it is
  connected).
- Lines (tag `net`, MAC `AA:BB:CC:DD:EE:FF`): info `AP client <mac> connected (aid <n>)`, `AP client <mac> got IP
  <ip>`, `AP client <mac> left (reason <n>: <text>)` for a normal leave (reasons 3, 8, 36); warning `AP client <mac>
  dropped (reason <n>: <text>)` for every other reason and `AP client <mac> rejected: wrong password`. Reason texts in
  `ap_log::reason_text` (IEEE 802.11 table 9-49 and the IDF codes 200-205), `unknown reason` otherwise.
- Signal (since 0.27.0): every line ends its bracket with the client's RSSI in dBm: `connected (aid <n>, RSSI <dBm>
  dBm)`, `got IP <ip> (RSSI <dBm> dBm)`, `left|dropped (reason <n>: <text>, last RSSI <dBm> dBm)`, `rejected: wrong
  password (last RSSI <dBm> dBm)`; `RSSI ?` / `last RSSI ?` when none is known. The net task reads the AP's station
  list (`esp_wifi_ap_get_sta_list`) once per drain that holds an event, never in the event handler, and keeps the last
  value per MAC in `ap_log::RssiTable` (8 entries, fixed, the oldest replaced, cleared at every AP start); a gone
  client's "last RSSI" is the value read at its previous event. No periodic line while a client stays associated. A
  summary carries the RSSI of its run's first event.
- Collapsing: the first event of a client (same MAC, kind, reason and address) is logged at once; equal events within
  `ap_log::kRepeatWindowMs` (60 s) are counted and logged as one summary per window, the same line plus ` (+<n> repeats
  in <s> s)`. A change of outcome of the client (failure to success or back) ends its other runs with their summary
  first; a quiet window frees the client's slot; `ap_log::kSlots` (8) clients are followed, the least recent is evicted
  with its summary; stopping the AP logs every pending summary.
- The SDK handler (`sys_evt` task) only posts to a static queue of 16 events, drained by the net task every
  `cfg::kNetTaskPeriodMs`. Events lost to a full queue: `AP client events lost: <n> (queue full)` once per AP run and
  `AP client events lost in this AP run: <n>` at the AP stop when more were lost. These values are platform values in
  the library and the driver (like `kCrashRetryDelayMs`), not product `cfg`.
- The wrong-password event (`WIFI_EVENT_AP_WRONG_PASSWORD`, no Arduino event, registered with the IDF event loop)
  comes only from a protected AP; an open AP has none. Whether the SDK raises it is not yet seen on hardware; a wrong
  key may show as `dropped (reason 15: 4-way handshake timeout, wrong password?)` instead.

Web lines of AP clients (since 0.28.0, op. 2026-11-20): the web server logs the TCP sessions and HTTP requests of
clients that arrived on the configuration AP (local address = AP address), so a client whose page does not open shows
whether its traffic reaches the device (`src/web/http_server.cpp`, decisions and formats in `lib/web/web_ap_diag`,
native tests `test_web_ap_diag`). Nothing for a product to supply; nothing is built on a board without Wi-Fi.

- Lines (tag `http`, client IPv4 from `getpeername`, an IPv4-mapped IPv6 address read as IPv4): info `AP web:
  <ip>:<port> connected (fd <fd>, clients <n> of <limit>)` for an accepted session; warning `AP web: <ip>:<port>
  refused: no free web session (limit <limit>)` for a session the client limit refuses (the debug line of every
  refused session stays); info `AP web: <ip> <method> <path> host <host> -> <verdict>` for each request, with the
  Host verdict `allow`, `redirect` or `refuse`, the path without the query cut at 64 characters, the Host cut at 64
  (`-` when missing or longer than the server's 63-character Host buffer). Never the query, body, cookies or other
  headers.
- Budget: `ap_diag::kApWebLinesPerClient` (8) lines per client address and AP run; the 9th becomes `AP web: <ip>
  further lines suppressed until the AP restarts` (once), the rest is dropped. `ap_diag::kClients` (4) addresses are
  followed, the oldest replaced by a new one (whose budget starts anew). Every AP start resets it: the net snapshot's
  `ap_run` (AP starts since boot) changes and the httpd task, the budget's only writer and reader, starts anew.

## 25. Configuration AP channel survey (since 0.29.0, op. 2026-11-20)

Before the configuration AP starts, a short scan picks the least used of channels 1, 6 and 11
(`src/net/link/wifi_ap.cpp`, decisions in `lib/net/net_ap_channel`, native tests `test_net_ap_channel`).

- Switch: `cfg::kApChannelSurvey` (`bool`, required in every product's `app_config.h`). `false` = the AP always starts
  on `cfg::kApChannel`, the behaviour of 0.28.0.
- Conditions: the survey runs only with the switch on, on a board whose station may be the uplink
  (`board::kNetOffer.wifi`), while the station is not connected (the AP follows the station's channel) and the AP
  interface is not up yet (re-configuring a running AP keeps its channel and its clients). Otherwise the AP starts at
  once on the channel of the last start of this boot (`cfg::kApChannel` at first).
- Scan: the shared radio scan of the net task (one scan at a time; the page and roam scans wait), active, every
  channel, the product's `cfg::kWifiScan*` dwell, hidden networks included; a station connection attempt in progress
  is stopped first, as for the page scan. Non-blocking: the net task polls it every pass and brings the AP up when it
  ends. Deadline `14 x cfg::kWifiScanMsPerChannel + 1000 ms`.
- Score: weight `w = clamp(rssi + 100, 1, 70)` per network; overlap `f(d) = 5 - d` for `d = |channel - candidate| <= 4`,
  else 0; `score[c] += w * f`; an HT40 network adds the same for its secondary channel `primary +/- 4` (only within
  1..14); records with primary 0 or above 14 are ignored. Channels 12 and 13 are not candidates.
- Pick: the lowest score; ties go to the channel of the last start of this boot, then `cfg::kApChannel`, then the
  lower channel. An empty scan is a tie of all.
- Log (tag `net`): info `AP channel <ch> chosen (score 1:<a> 6:<b> 11:<c>, <n> networks seen)`; on failure (radio busy,
  scan start refused, driver reported a failure, timeout, aborted) one warning `AP channel <kApChannel> (default): scan
  failed: <reason>` and the AP starts on `cfg::kApChannel`. A stop while the survey runs aborts the scan and logs
  `configuration AP start cancelled`.
- No status field: the chosen channel is in the log only (the AP start line, section 24).
- Since 0.32.0 the survey also fills the AP map (section 27) when `cfg::kApMapSize` is above 0: every record goes into
  it and the per-SSID list is published as the scan result, so the page list exists from the AP start.

## 26. Wi-Fi setup wizard (optional, since 0.31.0, op. 2026-11-20)

The page on the configuration AP sets the station network in one flow: admin password, network list, SSID and
password, a trial connection, and on success a restart into the new network. Network settings are stored only after a
successful trial (no save-and-rollback).

- Product part: register the routes with `web::register_wifi_setup(server)` (`web/wifi_setup.h`, `kWifiSetupRoutes`
  = 2 in `kRouteCount`; `cfg::kHttpMaxUriHandlers` must still hold them), call `web::wifi_setup_step()` from the app
  loop every pass (any task), and define `bool web::wifi_setup_commit(const char *ssid, const char *pass)` (httpd task;
  weak default `src/web/wifi_setup_commit.cpp` returns false = `saveFailed`): store `ssid` and `pass` as the station
  network with `ip_mode` `dhcp`, write it persistently, notify no settings listener (the net task already runs these
  credentials and restarts next); true = stored. Without `register_wifi_setup` nothing changes for the product.
- `POST /api/wifi/setup` `{"ssid","password"}`: login (`require_auth`); a request that did not arrive on the
  configuration AP gets 403 `kreator sieci działa tylko w sieci konfiguracyjnej urządzenia`; 400 `{"field":"ssid"}`
  `podaj nazwę sieci (1–32 znaki)` (1-32 bytes, no control byte); 400 `{"field":"password"}` `hasło sieci: puste albo
  8–63 znaki lub 64 cyfry szesnastkowe`; 409 `próba połączenia już trwa` while a trial runs; 409 `urządzenie jest już
  połączone z siecią` when the uplink is up (or is Ethernet) and no trial runs; started: 202 with the GET body.
- `GET /api/wifi/setup` (open read, configuration AP only, else 403 as above): `{"state","reason","ssid","ip",
  "hostname","apSsid","restartInS"}`. `state` `idle connecting saving restarting failed`; `reason` `""
  wrongPassword notFound noAddress timeout saveFailed`; `ip` the trial's DHCP address (saving, restarting);
  `hostname` from `net::status()`, `apSsid` from `net::ap_ssid()` (the page names both for after the restart);
  `restartInS` the countdown while restarting. A read in `restarting` tells the net task the page saw the result.
- `GET /api/auth` gets `apSetup` (bool) only when `register_wifi_setup` ran: true when the request arrived on the
  configuration AP, the board's station may be the uplink (`board::kNetOffer.wifi`), the decided uplink is the station
  or none yet, and the uplink has no address or a trial is not idle (`lib/web/web_ap_setup`).
- Trial (`net::wifi_trial_start`, `net/wifi_trial.cpp`, built on every board with its station calls compiled out
  without Wi-Fi since 0.37.2, logic `lib/net/net_wifi_trial`, net task): the station uses
  the trial credentials and DHCP over the settings copy (every reload keeps them); the reconnect is not paused by
  clients of the AP and its scan names the SSID (hidden networks answer); the AP is held (`net_uplink::Input::ap_hold`,
  never in `off`). Failure: two handshake failures (reasons 15, 14, 202, 204; one alone happens on a weak link) =
  `wrongPassword`; reasons 201, 210, 211, 212 or two reconnect scans without the SSID = `notFound`; associated without
  an address for 15 s = `noAddress`; the deadline `kWifiConnectTimeoutMs + 14 x kWifiScanMsPerChannel + 1000 + 15000`
  ms = `timeout`; the credentials are dropped and the station returns to the stored settings. Success: `saving`
  (`wifi_setup_step` queues the store to the httpd task once: `net::wifi_trial_credentials`, the hook,
  `net::wifi_trial_stored`, copies zeroed), then `restarting`: restart through `supervisor::restart_now(WifiSetup)`
  10 s after the page first read the result, at the latest 45 s after the store (90 s before 0.32.0; a client
  rejoins in about 5-20 s after the AP follows the station's channel, op. 2026-11-20).
- Since 0.32.0 (section 27): the trial's first connect goes to the strongest access point of its SSID in the AP map,
  by BSSID and channel, with no radio scan; an SSID not in the map is joined by name (one driver scan). A "not found"
  disconnect (201, 210, 211, 212) of the mapped connect is no failure but one connect by name per trial; handshake
  failures count as before. `POST /api/wifi/setup` answers 202 with the status line `202 Accepted` (before 0.32.0 it
  went out as `500 Internal Server Error`, the page showed "HTTP 500" though the trial ran).
- GET fields since 0.32.0: `stage` (`""`, `join` before the association, `address` waiting for DHCP, `save`,
  `restart`), `remainingMs` (time left of the stage: join until the trial deadline, address until 15 s after the
  association, restart until the restart; else 0), `bssid` (the mapped access point, else the one the station is
  associated with; `""` unknown), `channel` (0 unknown), `restartInMs` (`restartInS` kept).
- Radio: the AP follows the station's channel, so the setup client may drop when the station joins the network; the
  device keeps the result and holds the AP, the client joins again and reads it.
- First admin password on an open AP: its AP key applies at the next AP start (section 4.1), so the wizard runs on the
  open AP and the restart that ends it brings the AP up keyed.
- Logs (tag `net`): `Wi-Fi setup: trying '<ssid>'`, `Wi-Fi setup: connected, <ip>`, `Wi-Fi setup: failed: <reason>`,
  `Wi-Fi setup: settings stored, restart in <n> s`, `Wi-Fi setup: settings not stored`; never the password. Since
  0.32.0: `Wi-Fi setup: '<ssid>' from the AP map: AP <bssid>, ch <n>, <rssi> dBm (<k> APs)`, `Wi-Fi setup: '<ssid>'
  not in the AP map, connecting by name`, `Wi-Fi setup: mapped AP not found, connecting by name`.

## 27. AP map, scan owners, Wi-Fi stack diagnostics and AP statistics (since 0.32.0, op. 2026-11-20)

Operator order 2026-11-20: before the configuration AP starts, map the access points in range; the setup then needs no
Wi-Fi scan, and the trial joins the strongest access point of the chosen SSID.

| Constant | Type | Fixture | Meaning |
|---|---|---|---|
| `kApMapSize` | `uint8_t` | 0 | entries of the AP map (PSRAM, about 44 B each); 0 = no map, the scans of 0.31.0 |
| `kApStatsPeriodMs` | `uint32_t` | 0 | one AP statistics line this often while a client is on the AP; 0 = off |
| `kApStatsDump` | `bool` | false | after each statistics line the driver's buffer and power save statistics |

All three are required in every product's `app_config.h` (the compiler names a missing one); the fixture values keep
the behaviour of 0.31.0. Panel note: add the three names with the fixture values to keep the image unchanged.

- AP map (`lib/net/net_ap_map`, native tests `test_net_ap_map`; glue `net/link/wifi_ap_map.cpp`, net task): filled by
  every full scan, the AP channel survey (section 25) and the settings page scan. One entry per BSSID (the stronger
  reading kept); a full map replaces its weakest entry only by a stronger one; hidden access points are kept but never
  listed or chosen. Storage allocated in PSRAM on the first fill; no memory = one warning `AP map: no memory, no network
  list on the configuration AP` and no map. After the survey: info `AP map: <n> access points, <k> networks` and the
  per-SSID list (with `aps`, the access points per SSID, in `wifiscan::Network`) is the scan result.
- No page scan while the configuration AP runs or starts (`kApMapSize` above 0): `/api/wifi/scan` (also with
  `refresh`) answers the map's list with its age, info once per AP run `Wi-Fi scan answered from the AP map (<age> s
  old)`; without a map (survey off, failed or skipped) the scan answers `failed`, warning once per AP run `Wi-Fi scan
  refused: the configuration AP runs without an AP map`. `request_scan()` and `net.h` are unchanged; the full panel's
  scan outside the AP is unchanged.
- Trial by map: section 26.
- Wi-Fi mode: every mode change goes through one function and logs `Wi-Fi mode <from> -> <to> (<reason>)` (reasons
  `settings`, `station init`, `deinit`, `AP start`, `AP stop`, `scan <owner>`, `scan end`, `scan start failed`); a
  refused change logs the error `Wi-Fi mode <to> failed (<reason>)`. The mode the drivers want: AP on (or starting)
  AP+STA beside a started station with a network, else AP; AP off STA while the station is started, else the
  product's `kWifiModeUnused`. Every scan end returns to it.
- Power save: after an interface restart `Wi-Fi interface restart (mode <mode>): power save <none|min-modem|
  max-modem|?>`.
- Wi-Fi stack diagnostics (`net/link/wifi_stack_diag.cpp`; hypothesis, unconfirmed: the IDF stack loads
  `nvs.net80211` written by an older firmware before `setup()`, the AP stalls disappeared after a full flash erase):
  once per boot at the end of the station init `Wi-Fi stack at start: nvs.net80211 <n> entries; STA ssid
  <set|empty>, bssid <set|no>, ch <n>; AP ssid <set|empty>, ch <n>; protocol STA <b/g/n>; bandwidth STA <HT20|HT40>;
  PS <ps>; country <cc> <first>-<last> <auto|manual>` (`?` or -1 for a failed read, never an SSID or password text);
  after every AP start `AP radio: protocol <b/g/n>, bandwidth <HT20|HT40>, max clients <n>, auth <name>`. Nothing is
  erased or forced (op. 2026-11-20: no fix without evidence).
- AP statistics (`net/link/wifi_ap_stats.cpp`): with `kApStatsPeriodMs` above 0, while at least one client is on the AP
  (the timer starts at the first client and resets at 0 clients and at AP stop), one line `AP stats: <n> clients, ch
  <ch>, PS <ps>, internal heap <free> B (largest <blk> B); <mac> <rssi> dBm; ...` (clients that do not fit the 192 B
  line end as ` +<k>`); then with `kApStatsDump` `esp_wifi_statis_dump(WIFI_STATIS_BUFFER | WIFI_STATIS_PS)` (lines
  under the tag `wifi`), a failure warned once per boot `Wi-Fi statistics dump failed: <err>`.
- HTTP status lines (`lib/web/web_http_status`): every status the web code sends has its line (200 202 204 302 304 400
  401 403 404 405 408 409 411 413 414 429 431 500 503); a code without one is logged once per boot as an error `HTTP
  status <n> has no status line (programming error), sent as 500`. `scripts/build/check_status_codes.py <src
  dirs...>` fails when a literal status passed to `send_json send_error send_json_text send_trial status_line finish
  fail` lacks its line; products run it on `src platform/src`.
- Server error replies (`on_httpd_error`, `lib/web/web_http_error`): an httpd error on a path starting `/api/` gets the
  JSON error reply `{"error": "<Polish text>"}` (400 `błędne żądanie (HTTP 400)`, 404 `nie ma takiego adresu (HTTP
  404)`, 405 `ta metoda nie jest obsługiwana (HTTP 405)`, 408 `urządzenie nie dostało całego żądania na czas (HTTP
  408)`, 414 `adres żądania za długi (HTTP 414)`, 431 `nagłówki żądania za duże (HTTP 431)`, 500 `błąd wewnętrzny
  urządzenia (HTTP 500), spróbuj ponownie`, any other listed status `błąd urządzenia (HTTP <n>)`; 501 and 505 keep the
  default reply); other paths keep the default reply; warning once per status per boot `httpd error <status> on
  <method> <path>` (path without the query, at most 64 characters).

## 28. Wi-Fi transmit power limit (optional, since 0.37.0)

`net::set_tx_power(int8_t qdbm)` (`net.h`, any task, an atomic) asks for a limit of the radio's transmit power in
0.25 dBm units: 0 = no limit (the default), else 8..84 (the `esp_wifi_set_max_tx_power` range, 2 to 21 dBm); other
values are ignored. Decisions in `lib/net/net_wifi_tx` (native tests `test_net_wifi_tx`), glue `net/tx_power.cpp`.

- Why here: only the network task may call the Wi-Fi driver (esp32-cpp §Concurrency), and only it sees the interface
  restarts after which the limit must be applied again. The setting itself stays in the product's settings (not in
  §5): a new contract field would force every product to add a setting; with the setter a product that does not want
  the limit never calls it.
- Panel note: no change needed; a product that never calls the setter keeps its behaviour bit-exact (the driver is
  never called while the request was always 0).
- The network task, one pass after the power save pass while the station or the AP is started: before its first
  driver call it reads `esp_wifi_get_max_tx_power` once as the baseline (the radio's own power); the wanted limit is
  the request while the configuration AP is off, else the baseline (the rescue AP always runs at full power, so a low
  limit never makes it unreachable); a return to 0 applies the baseline. Change-only: applied on change and after an
  interface restart (the power save detection: Wi-Fi mode change or new station connection); a failure is logged once
  (`Wi-Fi TX limit <x> dBm failed: <err>`) and retried only after a change or restart; a change logs
  `Wi-Fi TX limit: wanted <x> dBm, in effect <y> dBm` with the read-back (the driver quantizes).
- The power in effect stays `Status::tx_power_qdbm`. Roaming and scans are unchanged. Whether the driver keeps the
  limit over an interface restart without the re-apply is not measured (unproven); the re-apply makes it irrelevant.

## 29. Access point list and the station's access point (since 0.37.0)

`net::ap_list(net::ApRow *out, size_t cap, uint32_t &age_ms)` (`net.h`, any task; the row type `ap_map::Row` until
0.37.1) copies the per access point list of the AP map (§27): one `net::ApRow {ssid, bssid, channel, rssi, secure}` per
non-hidden access point heard by the last full scan, strongest first (ties by BSSID bytes), at most `cap`; `age_ms` =
since that scan, `UINT32_MAX` when there is none. It returns the rows copied, `SIZE_MAX` when the lock is busy.

- Lock: the AP map is owned by the network task and not thread-safe; at the end of every full scan (`ap_map_end()`) the
  network task copies `Map::rows()` (`lib/net/net_ap_map`, native tests `test_net_ap_map`) into a PSRAM array of
  `cfg::kApMapSize` `net::ApRow` rows under the scan result's lock (`s_mutex`); `ap_list()` waits for it at most 50 ms,
  like `scan_result()`. The array is allocated with the map storage; without memory there is no list (one warning).
- `net::Status` gains `bssid` (`XX:XX:XX:XX:XX:XX`, '' when not associated) and `channel` (0) of the station's
  association, filled beside `rssi` from `WiFi.BSSID()` / `WiFi.channel()`.
- Panel note: no change needed; with `cfg::kApMapSize` 0 `ap_list()` always returns 0, and the two status fields are
  new members a product reads only when it wants them.
- 0.37.1: `net.h` includes no Wi-Fi-only library header (`net_ap_map.h` is built only with the feature `wifi`, so a
  board without Wi-Fi failed to compile every file that includes `net.h`); the row is the plain `net::ApRow` of
  `net.h`, field for field the same as `ap_map::Row`. A product that named `ap_map::Row` for `ap_list()` names
  `net::ApRow`. `check_targets.py` checks every shared file also for each board without Wi-Fi.

## 30. Shared helpers (since 0.39.0, agreed 2026-11-23)

Generic helpers a product may call instead of keeping its own copy. Additions only; nothing a product supplies changes.
Pure libraries (native tests under `test/native/`) unless the entry says `src/`.

- Text, `lib/core/core_text` (namespace `core_text`, any thread):
  - `utf8.h`: `size_t utf8_char_len(string_view, size_t pos)` (1-4, 0 = invalid or end), `bool utf8_valid(string_view)`,
    `bool utf8_next(string_view, size_t &pos, uint32_t &cp)`, `size_t utf8_cut(string_view, size_t max_bytes)`,
    `size_t utf16_length(string_view)` (JS `String.length`: above U+FFFF counts 2), `size_t utf16_cut(string_view,
    size_t max_units)` (never splits a pair). Valid = RFC 3629 (no overlong, surrogate or code point above U+10FFFF);
    a walk over invalid text counts each invalid byte as one character of one byte and one UTF-16 unit.
  - `text_blank.h`: `is_ascii_blank(char)` (space, `\t \n \v \f \r`), `is_js_blank(uint32_t cp)` (the
    `String.prototype.trim()` set: U+0009-U+000D, U+0020, U+00A0, U+1680, U+2000-U+200A, U+2028, U+2029, U+202F,
    U+205F, U+3000, U+FEFF), `string_view trim_ascii_view(string_view)`, `string_view trim_js_view(string_view)` (an
    invalid byte stops the trim), `bool all_digits(string_view)` (non-empty, '0'-'9'), `int hex_value(char)` (0-15,
    -1).
  - `base64.h`: RFC 4648 section 4 with '=' padding: `base64_encoded_len(n)`, `base64_decoded_max(text_len)`,
    `bool base64_encode(const uint8_t *, size_t, char *out, size_t cap)` (writes a NUL; cap >= encoded_len + 1),
    `bool base64_decode(string_view, uint8_t *out, size_t cap, size_t &out_len)` (refuses a length that is no
    multiple of 4, characters outside the alphabet, misplaced '=', non-zero padding bits, a short buffer).
- Millisecond clock, `lib/core/core_ms_clock/ms_clock.h`: `constexpr bool ms_clock::reached(uint32_t now, uint32_t
  at)` and `constexpr int32_t ms_clock::elapsed(uint32_t now, uint32_t since)` on a wrapping 32-bit clock; right
  while the two times lie at most `ms_clock::kMaxSpanMs` (2^31 - 1 ms, 24.8 days) apart. The shared code uses them
  for its own deadlines (supervisor restart and OTA mark, socket budget, portal schedule, file system probe).
- IPv4 text, `lib/net/net_text`: `bool net_text::ipv4(uint32_t addr, char *out, size_t cap)` beside the octet form;
  `addr` is the lwIP / esp_netif word (`ip4_addr_t.addr`, `esp_ip4_addr_t.addr`): network order in memory, first
  octet in the lowest byte on the ESP32. `bool net_text::parse_ipv4(const char *, uint8_t (&)[4])` and `(const char
  *, uint32_t &)` (same word order): exactly 4 dot-separated parts of 1-3 digits, 0-255, no leading zero except
  "0", nothing else; the output is unchanged on failure.
- NVS, `src/core/nvs_handle.h` (namespace `core_nvs`): `Handle` (`esp_err_t open(const char *ns, Mode::ReadOnly |
  Mode::ReadWrite)`, `close()`, `is_open()`, `get()`; closes in its destructor, no copy), `bool has_entries(const char
  *ns)` (creates nothing), `esp_err_t erase_namespace(const char *ns)` (an empty or missing namespace is left alone
  and gives `ESP_OK`; no log). The cross-product switch (section 19) erases through it.
- Security headers, `src/web/http_util.h`: `void web::set_security_headers(httpd_req_t *)` sets `X-Frame-Options:
  DENY` and `X-Content-Type-Options: nosniff`; every shared reply that set them inline uses it; a product's own raw
  reply calls it.
- JSON into a fixed buffer, `lib/web/json_buf` (namespace `json_buf`): `Writer(char *buf, size_t cap)` with `raw()`,
  `string()`, `integer()`, `unsigned_integer()`, `boolean()`, `overflow()`, `length()`, `c_str()`. Strings are
  escaped exactly like `JSON.stringify`: `\" \\ \b \f \n \r \t`, other bytes below 0x20 as `\u00xx` (lower-case),
  nothing else. After an overflow the text is incomplete and every later write is dropped. `char
  json_buf::escape_letter(char)` is the one table of the short escapes (`json_stream` uses it).
- Since 0.43.0 `lib/web/json_buf/src/json_escape.h` (namespace `json_escape`, header only) for writers `Writer` does
  not fit: `write(text, sink)` hands a sink the escaped bytes of `text` (no quotes, the same escapes), `quoted(text)`
  returns `JSON.stringify(text)` as a `std::string`.
- File replace, `lib/core/core_file_replace/file_replace.h` (C stdio on any VFS path; not for FAT, whose rename does
  not replace): `Result file_replace::write_replace(const char *path, const void *data, size_t len)` (writes
  `<path>.tmp`, checks write, flush, `ferror` and `fclose`, removes the temp on failure, renames over the target;
  `Ok BadArgs Open Write Close Rename`), `result_name(Result)`, `Recovery recover_temp(const char *path)` (removes a
  leftover temp at start: `None Removed Failed`). Paths up to `kPathMax` (128) bytes with the suffix and the NUL.
- CRC-32, `lib/core/core_crc/crc32.h`: `uint32_t core_crc::crc32(uint32_t crc, const void *data, size_t len)` (IEEE
  802.3, continuable; `log_tail::crc32` calls it).
- From the first product, product-neutral:
  - `src/core/uptime.h`: `uint32_t uptime::seconds()` (64-bit ESP-IDF timer), `uptime::kUsPerMs`.
  - `src/core/file_close.h`: `bool core_file::close_checked(fs::FS &, fs::File &, const char *path)` (Arduino FS:
    closes and compares the size read back with the bytes written).
  - `lib/core/core_seq_copy/seq_copy.h`: `seq_copy::write(seq, mutate)`, `seq_copy::read(seq, src, dst, tries,
    wait)` (seqlock; writers serialised by the caller, counter in internal RAM).
  - `lib/core/core_retry_gate/retry_gate.h`: `retry_gate::RetryGate(interval_ms)` with `due()`, `mark()`, `reset()`.
  - `lib/net/net_connect_queue/connect_queue.h`: the lock-free request queue of TCP connects handed to the net task
    (`net_connect::Queue` `post/take/release/begin/finish`, `connect_started()`, `wait_left()`; slots in internal
    RAM). The net task side that owns the slots and runs `connect()` stays in the product (it sizes the queue with a
    product constant and runs it from its `net_task_wait()`, section 7); a product without such a task does not link
    the library.

## 31. Fault notifier (since 0.40.0)

The policy of fault notifications (`sms-alerts.md` §Policy, §Aggregation) as a pure library,
`lib/notify/notify_policy` (namespace `notify`, needs `core_text` and `time_zones`). A product adds
`$PROJECT_DIR/platform/lib/notify` to `lib_extra_dirs` and defines one `constexpr notify::Config`:

- `CatalogEntry { code, severity, text, source, selectable, default_enabled }`: the one catalogue entry type (the
  product's fault list uses it, never a copy); `severity` is `Critical`, `Error`, `Warning` or `Never` (never sent);
  `text` at most 40 characters; `selectable` = offered in the fault selection; `default_enabled` = the default
  selection, a code with `false` is switched off until the admin enables it (a per-code change in `Settings::codes`
  wins).
- `Texts { tags[3], more, daily_limit, recovery_tag, test }`: every word of a message in the product's language,
  tokens `<k>`, `<Name>`, `<HH:MM>`; parts at most 40 characters, the test pattern at most 160.
- `Config { catalogue, texts, windows (1-4), recovery, recipient_required, budget_visible, log_entries, default_name,
  default_prefix }`; `valid(Config)` is checked by `static_assert` in `notify::Policy<kConfig>`.
- `Policy<kConfig>::step(faults, settings, state, now_ms, ready, settled)` returns the messages, the new state, the
  queue (`Reason` gather, hours, repeat, cap, recipient, path, held) and the severities without recipient (only with
  `recipient_required`); `refund(state, message)` undoes a message the channel did not accept; `test(settings, state,
  now_ms)` builds the test message to `Settings::recipient` (since 0.47.0; before, a `recipient` argument). With
  `recovery` false no recovery code is referenced.
- `Settings` / `SeveritySettings` hold values only (`defaults(config)` = the operator table); `Settings::await_answer`
  (since 0.41.0, default false) = the receiver of the generic contract answers on the result topic. The JSON schema,
  the store, routes and page are added by the next stages and extend this section.
- Since 0.41.0 `Config` has four trailing fields with defaults (positional initialisers of 0.40.0 still compile):
  `contract` (`Contract::Generic` or `Contract::ZteOrder`), `ref_slug` (default `notify`, 1-20 characters a-z 0-9),
  `faults_max` (1-20, default 20) and `outbox` (1-16, default 16); `valid()` checks them.
- State, message and queue JSON (`state_to_json`/`state_from_json`, `message_to_json`/`message_from_json`,
  `queue_to_json`) keep fixed keys; a damaged state keeps its valid parts.

### Transport (since 0.41.0)

`lib/notify/notify_transport` (needs `notify_policy`, `core_text`; one owner task, not thread-safe):

- The contract is data: `ContractSpec { send_topic, answer_topic, answer_always, prefixed, payload }`;
  `contract_spec(contract)` returns the spec of a contract (since 0.49.0 a function of the value; the template
  `contract_spec<Contract>()` is gone, both payload functions are linked). `Transport(ref_slug, faults_max)`;
  `start(spec, message, name, await_answer)` takes the spec of `Settings::contract` for that message. Generic:
  `<prefix>/notify`, answer on `<prefix>/notify/result` only with `await_answer`, payload exactly `{ref, name, kind,
  severity, to, text, faults, more, ts}` (`kind` fault, recovery or test; `severity` '' for a test; `to` '' without a
  recipient; at most `faults_max` faults `{code, severity, text, source, since}`, `more` the rest; times ISO UTC).
  zteBridge order (since 0.59.0, op. 2026-12-01): the fixed topic `/internet/mc889/sms/send`, payload exactly
  `{to, text, ref}`, the answer on the fixed `/internet/mc889/sms/sent` always awaited; the prefix setting does not
  apply to it (`prefixed` false; before 0.59.0 `<prefix>/sms/send` and `<prefix>/sms/sent`). `send_topic(spec,
  prefix)` is the publish topic, `answer_topic(spec, prefix)` the runtime's subscription. `is_answer_topic(topic,
  zte)` tells whether an incoming message is a notifier answer (a topic ending in `/notify/result`, or the fixed
  zteBridge answer topic with `zte`); constants only, any task.
- `ref` = `<ref_slug>-<epoch ms>-<n>`, at most 64 characters, new for every attempt.
- MQTT format setting (since 0.49.0): `Settings::contract` chooses the contract at send time and the answer topic
  `answer_topic(out, cap)` follows it (the product resubscribes on a new `settings_generation()`); `Config::contract`
  is only its default. Generic is the default for products used by others; the zteBridge order is allowed for the
  operator's own home projects (sms-alerts.md §Transport). `ServiceCore`/`Service::spec()` is gone.
- `Port { publish(topic, payload) -> id or negative, acked(id) }` is the product's MQTT client (QoS 1, retain false).
  `Transport::start/poll/on_answer/take_retry`: no broker acknowledgement in 10 s or an answered `busy` is retried
  60 s later, at most 3 retries; a configuration error (`unknownRecipient`, `sendDisabled`, `invalidOrder`,
  `emptyText`, `textTooLong`), `notSent` or no answer in 90 s ends without a retry. Without an awaited answer the
  acknowledgement means sent; an answer before the acknowledgement counts as one; an answer of another ref is
  ignored. Answer fields are cut to 200 characters; zteBridge `recipients` keep id, channel, status, hint and detail,
  never a number.

### Service (since 0.41.0)

`lib/notify/notify_service` (needs `notify_policy`, `notify_transport`; one owner task, others read its published
copies): `Service<kConfig>` with `step(faults, settings, now_ms, mono_ms, ready, settled)`, `pump(mono_ms, wall_ms,
connected, prefix, port)` every pass, `on_answer(payload, wall_ms)`, `send_test(settings, now_ms)` (since 0.47.0),
`load`/`settled_on_load`/`save`, `status_json` (`{path, warnings, today, queue, log}`) and `warning_count`.

- Delivery queue of `outbox` messages, one at a time; a full queue refunds the message and logs it `noAck`. A message
  counts against the caps once the broker acknowledged an attempt; it is refunded only when none was.
- Log of `log_entries` messages (newest first; full fault list, outcome, ref, error, recipients, answer time; the
  member `channel` only for a non-MQTT channel). State file `{version: 1, state, log, path: {lastAnswer, configFault,
  bridgeSilent}, inFlight: [{id, sms}]}`; another version is refused with nothing taken, messages in flight at the
  last save are refunded on load and their entries become `noAck`.
- Warnings in order: none with the master switch off; `notConfigured` (empty prefix: never ready, nothing sent);
  `mqttOff` or `brokerDown` (with `recipient_required` only when the recipient is set and a severity is enabled);
  `bridgeSilent` only when the answer is awaited; `configFault`; `recipientMissing`.
- Since 0.42.0 `pump(..., port, hook)` takes a `ChannelHook *` (default nullptr = MQTT only): an active hook
  (`active(settings)`) gets every message that starts instead of the transport (`start(message, ref, mono_ms)`, then
  `poll(mono_ms)` until its result); the log entry and `PumpResult::channel` carry `name()`. A hook that cannot start
  or turns inactive mid-message ends it as `noAck` (refunded). `send_test` refuses an empty prefix as
  `TestRefusal::NotConfigured` before the policy.

### Request handoff (since 0.52.0)

`lib/notify/notify_handoff` (needs nothing; one asking task and one owner task, lock-free, the object in internal
RAM): `Handoff` with `ask()`, `done()`, `drop()`, `abandon()`, `take()` for the asker and `claim()`, `finish()` for
the owner; the state table is in `notify_handoff.h`. The runtime uses it for the test request.

### Web API (since 0.42.0)

`lib/notify/notify_api` (needs `notify_policy`, `notify_service`, `web_session`; pure). Key names and paths are the
product's: `Keys { enabled, prefix, name, daily_cap, segments, severities, codes, await_answer, recipient,
mqtt_format }` (`recipient` since 0.47.0, `mqtt_format` since 0.49.0) and `Routes { status, catalog, settings, test }` (full paths).

- `Api<kConfig>::to_json(settings, keys, out)`: every key; a severity object is `{enabled, window, gatherS,
  repeatS, dailyCap}` (its `recipient` member is gone since 0.47.0) with `window` `"HH:MM-HH:MM"` when `windows` is 1,
  or `windows` (1..`windows` texts) instead of `window` above 1; codes only the changed ones `{enabled, severity}`.
- `load_stored(obj, keys, out, refused)`: each key validated alone, a refused one keeps its default and goes to
  `refused` (count returned); a stored `windows` list on a one-window product reads its first text.
- `normalize(obj, keys, out)` returns the refused key or nullptr. `patch(request, current, keys, out)` →
  `{ok, field, kind}`: an unknown key, or an unknown severity field (`windows` on a one-window product) is
  `Field::Unknown`; severity objects merge field by field over the current ones (a `window` replaces `windows` and the
  reverse), codes are replaced whole. Ranges: name 1-20 characters (trimmed, no control character), prefix 1-47 of
  `A-Z a-z 0-9 / _ -` ("" = the product default), global cap 0-100, segments 1-5, recipient id or "", gather 0-3600 s,
  repeat 0 or 900-604800 s, severity cap 0-50, window over midnight allowed; codes only selectable ones, severity
  critical, error or warning; an entry equal to the catalogue default (also `default_enabled`) is dropped.
- `catalog_json(catalogue, settings, out)`: `{code, text, source, severity, chosen, enabled, defaultEnabled,
  selectable}` per entry (`defaultEnabled` since 0.47.1).
- Settings body (since 0.47.1): the page sends in `codes` only the rows that differ from their catalogue default and
  always the `codes` key while the fault selection is shown (`{}` resets every code). The route reads at most
  `settings_body_max(catalogue)` bytes: `kSettingsOtherMax` (4096, the generic body limit, for every other member)
  plus, per selectable code, its quoted key and `kCodeValueMax` (42) bytes; computed at compile time.
- `file_state(exists, read_ok, json_object)` → `Loaded`, `Missing`, `Damaged` (kept as `<path>.bad`, defaults) or
  `Unread` (defaults, `save_allowed()` false until restart).
- Replies (`RequestReply {status, text, field}`, Polish texts): `test_reply` 200 queued, 400 recipient or cap
  (field `recipient`), 400 not configured (field: the prefix key), 409 no clock, 503 busy; `save_reply` 200, 400
  with field and its text, 503 unread file or lock busy, 500 write failed. A save stored but not taken because a
  lock stayed busy has `SaveOutcome::pending` and answers 200 with `kSavedPendingText` (the values take effect at the
  next start, since 0.52.0). `route_access`: `OpenRead` for both GETs, `Session` for both POSTs
  (`web_session::decide()`).
- `status_head`/`compose_status`: the status body is `{"settings":{…},` followed by the members of the published
  `status_json` object.

### Runtime and routes (since 0.42.0)

Optional: a product with `notify/notify_product.h` (included by name, like `web/ws_product.h`) gets `src/notify/` and
`web/api_notify.cpp`; without it nothing of them is compiled. The header defines in `namespace notify`: `constexpr
Config kConfig`, `constexpr Keys kKeys`, `constexpr Routes kRoutes`, `kSettingsPath` and `kStatePath` (file system
paths), and the functions `void collect(std::vector<Fault> &faults, bool &settled)` (the one fault model, owner
task), `const char *zone_rule()` (the POSIX zone rule of the device, any task) and `bool clock_set()` (wall clock
valid). It needs the three `cfg` constants of section 8.

- `notify::init()`: start task, once, file system mounted, before the owner task; loads the settings file.
- `notify::pass(port, hook, mqtt_enabled, connected)`: the product's MQTT owner task, every pass (its stack may write
  flash). The first pass allocates the service and loads the state file; then the test request, a step on a fault
  change, a settings or zone change or every `kNotifyTickMs` (none before `clock_set()`, logged once), the pump, the
  state file on change and the published status state and warnings.
- `notify::on_answer(payload)` for messages of the answer topic; `answer_topic(out, cap)` is that topic (subscribe
  on every connect before any send; 0 = none, only with `await_answer` or a contract that always answers, -1 too
  small or busy); `settings_generation()` changes with every save (reconnect when the topic changed).
  `answer_message(topic)` (since 0.59.0, any task, also the MQTT event handler) tells whether a message is a notifier
  answer; a product that routes incoming messages to its own inputs (for example by topic suffix) asks it first and
  hands such messages to the notifier, otherwise a zteBridge answer on `/internet/mc889/sms/sent` never reaches it.
- Health hook: `warning_count()` and `warnings_json(JsonArray)` for the product's `/health/ready` and badge; never a
  notification.
- `add_listener(void (*)())` (at most 4) is called in httpd after a saved settings change.
- Backup (since 0.45.0): a product never reads the notifier's file or NVS itself. `stored_json(JsonObject)` (any
  task) writes every settings key in stored form, with `kHttpsChannels` true the protected channel values in clear;
  false when the settings lock stayed busy. The result holds secrets: only for the product's backup file, never an
  API reply or a log (core §7). `replace_settings(JsonObjectConst)` (httpd task) stores a whole object: no merge over
  the stored settings, a missing key (a secret too) takes its default; same validation, refusals (`field`, Polish
  text), file and NVS writes, generation bump and listeners as `save_settings()`; a refusal changes nothing.
  `replace_settings(stored_json())` gives identical settings. The pure parts are `Api::replace()` and
  `https::replace()`.
- Settings: one copy under a mutex, files via `file_replace::write_replace`, `FileState` handling with `.bad`; the
  state file the same, a file the service refuses counts as damaged.
- `register_notify(server)` (`web/routes.h`, `kNotifyRoutes` = 4; register before `register_assets`): GET status
  and GET catalogue behind `allow_read()`, POST settings and POST test behind `require_auth()`, bodies via
  `read_json()`; the test waits at most `kNotifyTestWaitMs` for the owner task under `supervisor::WdtRequestGuard`.
  The owner claims the request before it queues the test (`lib/notify/notify_handoff`, since 0.52.0): at the limit
  an unclaimed request is dropped (503, never sent); a claimed one gets a second `kNotifyTestWaitMs` for its answer,
  and a new test request is refused (503) until the owner has finished the claimed one.
  Status 200 is the body above, 503 before the first publish; catalogue `{catalog: [...]}`; settings 200 `{ok,
  message}`; test 200 `{ok, message, id}`.
- `src/` has no native harness: the runtime and the routes are checked by the product's device build and tests.

### HTTPS channels (since 0.43.0)

Optional direct channels szybkisms.pl and Pushover under the same policy (sms-alerts.md §Transport). The product's
`notify/notify_product.h` defines `inline constexpr bool kHttpsChannels`. With false the product has no
`notify/notify_https_product.h`: no HTTPS file of `src/notify/` compiles anything (no static object, no task, no
route, no channel key read or shown) and `notify::https_hook()` returns nullptr. With true it supplies
`notify/notify_https_product.h` (a header of its own because a channel key a product without the channels does not
define cannot be named in shared code; `notify_internal.h` asserts that it is present exactly when `kHttpsChannels`
is true) with `constexpr https::ChannelKeys kChannelKeys` (the eight keys `channel`, `szybkisms_token`,
`szybkisms_number`, `szybkisms_type`, `szybkisms_sender`, `szybkisms_sandbox`, `pushover_token`, `pushover_user`,
the suffixes `clear_suffix` and `set_suffix`, and `old_mqtt_name`, an older stored MQTT channel name read as `mqtt`, or
nullptr), `kSecretNamespace` (NVS namespace) and the NVS key names `kNvsSzybkismsToken`, `kNvsSzybkismsNumber`,
`kNvsPushoverToken`, `kNvsPushoverUser` (at most 15 characters), and `Routes::check` (the check route path).

- Library `lib/notify/notify_https` (namespace `notify::https`; needs `notify_policy`, `notify_transport`,
  `notify_service`, `notify_api`, `core_text`, `json_buf`; pure; `HttpTransport` and `HttpsHook` one owner task):
  `https_settings` (`ChannelSettings`, `normalize`, `load_stored`, `patch`, `to_json`, `file_json`, `public_json`,
  the protected values `protected_values`/`changed_protected`/`holds_protected`/`merge_protected`, `check_body`,
  `parse_channel`, `is_key`), `https_number` (`check_number`: Polish numbers only, premium ranges refused),
  `https_channels` (request builders byte-identical to the Node `JSON.stringify`, `reply_outcome`, `check_detail`,
  `redact`, `network_detail`, `channel_ready`, `host_of`, `left_until`, `want_again`), `https_json` (strict reader,
  nesting 32, 256 values), `https_transport` (`HttpPort`, `HttpTransport(ref_slug, pass_margin_ms)`, send limit
  15 s, check limit 8 s, port grace 5 s, retries as MQTT on `busy` and `noAck`), `https_hook` (`HttpsHook(config,
  port)`, backoff 15 min after `noAck`, `busy` after its retries or `timeout`, `gatewayDown` until a sent message, a
  changed channel fingerprint clears both, an alert held during the backoff, the test exempt) and `https_api`
  (Polish refusals of the channel keys and of a check body, `check_reply`).
- Settings: the channel keys are in the notifier's settings file except the four protected values (both tokens, the
  user key and the phone number), which live in NVS `kSecretNamespace`. A save writes the file, then the changed NVS
  values, and the old file back when they fail; the start merges NVS over the file, and a file that still holds
  protected values has them moved to NVS and is written again without them. A secret left out or sent empty keeps its
  value, `<key>Clear: true` drops it; the number sent empty is removed. The API shows every protected value, the
  number too, only as `<key>Set` (op. 2026-11-25), whoever asks; nothing protected is logged.
- Seam additions in `notify_service` (defaults keep the MQTT-only behaviour): `ChannelHook::pass(mono_ms, wall_ms)`
  (every pump), `ready(mono_ms)` (true), `configured()` (true), `path_json(JsonObject)` and `warnings(JsonArray)`
  (nothing). `Service::step`, `send_test`, `status_json` and `warning_count` take a trailing `ChannelHook *` (default
  nullptr). Under an active hook the policy decides with a settings copy whose recipient = `name()` when configured,
  else none (recipient required for that step: wait reason and warning `recipientMissing`), ready = `ready()`; the
  messages are queued on the active channel and one whose channel is no longer chosen when it starts is refused
  (`configError` `recipientMissing`, detail `channel changed`, refunded, no configuration fault); a change of the
  active channel clears the configuration fault; the hook's warnings replace `notConfigured` and the MQTT ones; a
  given hook adds `path.channel`, `path.gatewayDown` and `path.backoffUntilMs` (epoch ms or null). A configuration
  error of a hook message without an answer is a configuration fault at its wall time; a hook timeout never marks the
  MQTT receiver silent. `Policy::step` takes a trailing `require_recipient`. `Api::patch` takes a trailing
  `KnownKey extra_known` (captureless predicate: such a key is neither refused nor read). `SaveOutcome::refusal`
  overrides the refusal text of `save_reply`. `Config::owner_pass_ms` (default 100, 1..1000) is the longest owner
  pass, the margin of the check. `Transport::RetryNote::detail` carries the cleaned detail of an HTTPS attempt.
- Runtime: the product passes `notify::https_hook()` to `pass()`. `bool notify::start_https(supervisor::Task,
  supervisor::Stage)` starts the HTTPS task (`cfg::kTaskNotifyHttps`, internal stack: TLS opens TCP) from the
  product's start order, once, before the owner task (a product without the channels has no definition of it
  and calls it only under `if constexpr (kHttpsChannels)`, as the fixture does; `fixture-s3-n16r8-nohttps` compiles
  that path, since 0.44.1); the product lists the task, its stage and the socket service
  `NotifyHttps` (one socket, in its socket plan) and calls `expect_task` on success. The task uses
  `esp_http_client` with the certificate bundle, non-blocking steps, the lwIP DNS polled every 50 ms, no redirect, no
  keep-alive, 1.5 KB buffers (PSRAM), at most `kReplyMax` + 1 reply bytes, the client log tags silenced, no URL,
  header or body logged.
- The owner task's stack needs about 11.3 KB headroom for the reply parser (source 14 KB stack).
- Route `POST <kRoutes.check>` (`kNotifyRoutes` 5 with the channels): `require_auth()`, 404 before the owner's first
  pass, the body as `check_body` (400 with field and text), the check handed to the owner task and waited for at most
  8 s and two owner passes under `supervisor::WdtRequestGuard`; 200 `{ok, detail}` (credit or device count, or the
  reason, never a secret), also `{ok: false, detail: "timeout after 8 s"}`. The status body adds the public channel
  keys to `settings`.

### Page (since 0.44.0)

The shared page "Powiadomienia" (`sms-alerts.md` §GUI) for every product with `notify/notify_product.h`, in the phone
and desktop views of the shell. Product facts reach it only through the status body (one source: the product
header), never as a JS copy.

- Status body: `{"page":{…},"settings":{…},` then the state members. `page` = `windows`, `budget`
  (`Config::budget_visible`), `recipientRequired`, `logEntries`, `channels` (`kHttpsChannels`), `keys` (the
  `Keys` names as `enabled prefix name dailyCap segments severities codes awaitAnswer recipient mqttFormat`), `routes`
  (`status catalog settings test`, `check` only with the channels) and with the channels `channelKeys`
  (`channel szybkismsToken szybkismsNumber szybkismsType szybkismsSender szybkismsSandbox
  pushoverToken pushoverUser clearSuffix setSuffix`).
  Pure: `notify::PageFacts`, `page_facts(config, keys, routes, channels)`, `page_json`, `head_text`,
  `status_head(settings, facts)` (its former `(settings, keys, windows)` form is gone), `https::page_channel_json`.
- Scripts `js/notify_texts.js` (default texts, since 0.49.0), `js/notify_view.js` (pure HTML and request bodies)
  and `js/notify_page.js` (behaviour), in this order after `util.js` and `shell.js`.
  `notifyPage.mount(sectionEl, {status, helpButton, onStatus})` → `{show(), hide()}`: `sectionEl` is the section or
  an element inside it (the section id of the address hash comes from the nearest element with `data-section`, since
  0.52.0);
  `status` = the GET status path; `helpButton(key)` returns the product's field help element or null (keys are the
  text keys without the `notify` prefix); `onStatus(status)` gets every read (e.g. `setBadge(id,
  notifyView.navCount(status))`). The product calls `show()`/`hide()` from its `onShow` hook.
- `show()` reads the status and the catalogue once and draws; while shown and the window visible it refreshes the
  warnings, path, queue, log and today's counts every `STATUS_PERIOD_MS`, never redrawing a form with unsaved edits;
  503 shows `notifyStarting` and retries. Save through `saveBar()` (`status: true`); a 400 marks its field
  (`aria-invalid` and the message). The settings form is `novalidate`: Save shows the sub-tab of the first invalid
  field, reports it there and sends nothing (since 0.52.0). The test follows its log entry (90 s answer wait plus
  one period when `awaitAnswer` is on, else two periods); the check shows `{ok, detail}` beside its button.
- What each fact shows: `windows` 1 = one allowed-hours field per severity (key `window`), more = a list of 1..N
  (key `windows`) with "Dodaj okno" and "Usuń"; `budget` = the length budget field (else its key is never sent);
  `recipientRequired` = the rule line and a required recipient field; `logEntries` = the log size; `channels` = the
  channel choice with only the chosen channel's fields, the gateway rows of the path and the log channel column.
  Protected values are empty fields with "ustawiony"/"nie ustawiony" from `<key><setSuffix>` and a "Usuń zapisany"
  switch (`<key><clearSuffix>`); the number is never shown and goes into a save only when edited (empty = removal).
- Fault selection order (since 0.46.0): rows by notification text (Polish collation), ties by code; each column
  header is a button that sorts by that column (severities in severity order, sending first), a second click
  reverses; `aria-sort` on the sorted header. Sorting moves the rows in place (unsaved values, focus stay); a
  redraw keeps the chosen order. Pure: `notifyView.codeOrder(rows, key, descending)`.
- Sub-tabs and fault tables (since 0.48.0): a tab bar (`role=tablist`, arrow keys, Home, End) with „Ustawienia”
  (path, general and severity cards, queue, log, test) and „Kategorie powiadamiania” (the fault selection). The
  fault selection is three tables by the entry's default severity (critical, error, warning; a severity without
  selectable entries has no table), each sorted on its own, by text by default; the severity filter chips are
  gone. Above the tables one heading „Wybór usterek” carries the product's `CodesTitle` help (since 0.48.1). The
  tab is in the address hash `#<section>/kategorie` (written with `replaceState`); `mount().show(extra)`
  takes the hash part, without it the page reads `location.hash`. One settings form holds both tabs, so a save
  sends the fields of both.
- Access: reads open; the settings and test forms are `.needs-auth` with `data-auth-reason`, never disabled (shell
  §12.4); `api()` retries a 401 after a login.
- Texts: `PAGE_TEXTS` keys `notify*` (§4.4), defaults (`notify_texts.js`) added by `notify_view.js` at load,
  replaced by
  `setPageTexts()` after it loaded; `notifyPage` = "Powiadomienia".
- A product without a notifier lists `js/notify_texts.js`, `js/notify_view.js` and `js/notify_page.js` in
  `WEB_FEATURE_FILES` so its
  image leaves them out.

### One recipient (since 0.47.0)

Operator order 2026-11-26, both products: the notifier has one global recipient for every severity and for the test
message. One behaviour for every product; there is no `Config` switch.

- `Settings::recipient` (`std::string`, "" = not set; id rule `is_recipient`, at most `kRecipientMax` 32 characters);
  `SeveritySettings::recipient` is gone. `defaults()` gives "".
- `Keys` has 9 members; `recipient` is the last one. A product adds its key name when it pins 0.47.0 and checks
  `static_assert(notify::keys_valid(kKeys))` (`consteval`: every member set, not empty, all distinct). Load order of
  the keys: enabled, prefix, name, dailyCap, segments, recipient, severities, codes, awaitAnswer. `Field::Recipient`
  names `keys.recipient`; its refusal text is that of a refused test recipient.
- JSON: `to_json` writes `<keys.recipient>` at the top level and severity objects without `recipient`. `normalize`
  reads it trimmed and lower case (`recipient_form`): "" or an id, else `Field::Recipient`. `patch` refuses a
  `recipient` inside a severity object as `Field::Unknown`.
- Migration of stored settings (updates keep user data): when the object has no `keys.recipient` member, the global
  recipient = the first of critical, error, warning (this order) whose `severities.<name>.recipient` is a string that
  becomes a valid non-empty id after `recipient_form`; none gives "". Per-severity `recipient` members are read only
  for this rule and otherwise ignored, never refused, by `load_stored`, `normalize` and `replace` (old file, old
  backup); the next save writes the new form. A present but refused `keys.recipient` in a stored file is a refused key
  (counted, reported) with the default "", without a fallback to the old members. Pure: `migrated_recipient(stored,
  keys)`, `detail::recipient_setting`, `detail::migrate_recipient` (`notify_recipient_json.cpp`).
- Policy: every message goes to `settings.recipient`; piggyback takes every lower severity with open hours. With a
  required recipient (`recipient_required`, or an active HTTPS hook) and none set nothing is sent: every enabled
  severity waits with reason `recipient` and the warning `recipientMissing` lists every enabled severity.
- Service: under an active HTTPS hook the step and the test use a settings copy whose `recipient` = the hook's
  `name()` when configured, else ""; the channel's number or Pushover user key stays its own protected value and is
  never copied into `recipient`.
- Test route: `POST <test>` takes `{}` (other members ignored); `notify::test_recipient(body)` and the argument of
  `notify::request_test()` are gone. Replies unchanged (400 field `recipient` = no recipient or the cap).
- Page: `page.keys.recipient`. The MQTT fields of the general card have one input `name=<keys.recipient>`, label
  `Recipient` "Odbiorca (id u odbiorcy MQTT, wszystkie wagi)", `required` with `recipientRequired`. The severity table
  has no recipient column; the HTTPS recipient line stays. `RecipientRequired` = "Bez odbiorcy nic nie jest
  wysyłane.". The test card has no input: with MQTT the line `TestTarget` "Test pójdzie do odbiorcy {recipient}." (the
  saved value, "brak" when empty), with an HTTPS channel `TestChannel`; the text `TestRecipient` and its help key are
  gone. A product's help for `Recipient` now belongs to the general field.

### MQTT message format (since 0.49.0)

A user setting replaces the fixed product contract: the general card of the page has the select „Format wiadomości
MQTT” among the MQTT fields with „Ogólny (<prefix>/notify)” (`generic`) and „zteBridge (<prefix>/sms/send)”
(`zte`; since 0.59.0 „zteBridge (/internet/mc889/sms/send)”, a fixed topic); help key `MqttFormat`, texts
`notifyMqttFormat`, `notifyMqttFormatGeneric`, `notifyMqttFormatZte`.

- `Settings::contract` (`Contract`); `defaults(config)` gives `Config::contract`.
- `Keys` has 10 members; `mqtt_format` is the last one. A product adds its key name when it pins 0.49.0 (checked by
  `keys_valid`); load order: the 0.47.0 order, then mqttFormat. JSON value `generic` or `zte` (exact, lower case);
  anything else, also `null`, is `Field::MqttFormat` with „Format wiadomości MQTT: wybierz Ogólny albo zteBridge.”.
- Migration: a stored file without the key gets the product default; a stored bad value is reported by
  `load_stored` and gives the default.
- The page script list gains `js/notify_texts.js` before `js/notify_view.js` (the texts moved out of it).

### zteBridge format only in a private build (since 0.51.0, op. 2026-11-26)

A public image offers only the generic contract (`<prefix>/notify`); the zteBridge order, its texts and the format
setting are linked only into a private build.

- Switch: `build_switch::kPrivateBuild` (`src/core/build_switch.h`), the same source flag `PLATFORM_STARTUP_PORTAL`
  as section 21, no new flag. The runtime reads `notify::internal::kBuildConfig` = the product's `kConfig` with
  `Config::zte` = `&kZteFormat` in a private build, `nullptr` otherwise; the product's `kConfig` stays unchanged.
- `ZteFormat { spec, name, label, generic_label, refusal }` and `kZteFormat` (`notify_transport.h`, defined in
  `notify_zte.cpp` with `order_payload` and the order spec): every zteBridge literal of the notifier is there, so an
  image without a reference to `kZteFormat` holds none. `Config::zte` is the last `Config` member (positional
  initialisers stay valid).
- Without `Config::zte`: `defaults()` and `default_contract()` give `Generic` whatever `Config::contract` says;
  `contract_spec(contract, zte)` returns the generic spec; the format key is neither read nor written nor listed in
  the page (`keys.mqttFormat` and `mqttFormats` absent, so the page shows no select); a patch naming it is refused as
  an unknown key; `load_stored` reports a stored format value once through `refused` (the runtime logs it) and keeps
  the generic contract; `replace` drops it from a backup.
- With `Config::zte`: unchanged behaviour; the page member gains `mqttFormats` `[["generic", "Ogólny
  (<prefix>/notify)"], ["zte", "zteBridge (/internet/mc889/sms/send)", "/internet/mc889/sms/send"]]` (the third
  member since 0.59.0: the fixed topic; with that format chosen the page hides the prefix field, keeps its value in
  the saved body and shows the topic read-only as „Stały temat wiadomości”, help key `FixedTopic`), which the page
  uses for the select (the page
  scripts hold no zteBridge text; `notifyMqttFormatGeneric` and `notifyMqttFormatZte` are gone). A refused format
  value answers `ZteFormat::refusal` (`save_reply(outcome, windows, zte)`); `refusal_text(Field::MqttFormat)` gives
  the unknown-field text.
- Recipient (review R-17): `recipient_needed(config, contract)` = `Config::recipient_required` or the zteBridge order
  in effect; the policy step, the test and the `recipientMissing`/MQTT warnings use it, so the order without a
  recipient waits with `recipientMissing` instead of going out as `{"to":""}`. The generic contract keeps the
  product's rule; an active HTTPS hook still requires its recipient.
- `keys_valid` is unchanged: the product keeps its format key name (read only to report a stored value).
- `scan_release.py --public` refuses `/sms/send` and `/sms/sent` in the direct strings of `firmware.bin` (finding
  kind `zteBridge marker`).

## 32. Flash I/O task: PSRAM task stacks on a plain ESP32 (since 0.63.0, op. 2026-12-04, Z-1014)

On a plain ESP32 every flash operation, reads included, disables the cache, and ESP-IDF asserts when the calling
task's stack is in PSRAM (`spi_flash/cache_utils.c:127`; `esp_flash_read` reaches it through `start()` at
`esp_flash_api.c:972`). The ESP32-S3 SDK runs code from PSRAM and never disables the cache
(`SPI_FLASH_CACHE_NO_DISABLE`). LittleFS and NVS reach flash only through `esp_partition_read`,
`esp_partition_read_raw`, `esp_partition_write`, `esp_partition_write_raw` and `esp_partition_erase_range` (`nm -u` of
`libjoltwallet__littlefs.a` and `libnvs_flash.a` of panel.10). The tree wraps these five at link time
(`src/core/flash_io`): a call from a PSRAM stack on a board that needs it is run by the flash I/O task (internal
stack) while the caller waits; any other call runs at once. The caller's buffer is passed as is: ESP-IDF copies a
buffer outside internal RAM through its own bounce buffer (`esp_flash_api.c:946-994` reads, `:1117-1145` writes).

- Need: `flash_io::kNeeded` = `board_model::flash_proxy(board::kSpec.chip, cfg::kPsramStacks)` (`lib/core/board_base`):
  plain ESP32 and any PSRAM stack. False on ESP32-S3: the wrappers pass every call on and no task starts.
- Route (`lib/core/core_flash_route`, native tests): Direct without the need or from an internal stack; from a PSRAM
  stack Refuse (`ESP_ERR_INVALID_STATE`, logged once) in an interrupt, with interrupts masked, with the scheduler
  stopped or before the task runs; otherwise Proxy.
- A waiting caller's own task notifications that arrive during the wait are given back after it. Past
  `cfg::kFlashIoTimeoutMs` the device restarts with the reason given to `start()` (the task may still hold pointers
  into the caller's stack).
- Not routed: flash mapping (`esp_partition_mmap`, OTA, core dump; `check_flash_map`, unchanged) and direct
  `esp_flash_*` / `spi_flash_*` calls, which `check_targets.py` allows only in listed files (below). The partition
  table is read on the first `esp_partition_find*` call; on every product that is in `setup()` (internal stack).

What each product adds:

- `platformio.ini`: `${platform_common.build_flags}` in the `build_flags` of every firmware env (the five
  `-Wl,--wrap=` flags). Without it the image does not link (`__real_esp_partition_*` undefined), and `check_targets.py`
  names every env that lacks one.
- `app_config.h`: `cfg::kTaskFlashIo` (`TaskSpec`, internal stack, `psram_stack` false; fixture `{"flash_io", 3 *
  1024, 4, 0, false}`: priority above the PSRAM-stack tasks it serves) and `cfg::kFlashIoTimeoutMs` (`uint32_t`, below
  `kWdtTimeoutMs`; fixture 2000: one 4 KB sector erase takes up to about 400 ms). Both are compile checks.
- `platform_lists.h`: task `X(FlashIo, "flash_io", cfg::kTaskFlashIo.priority)` in `PLATFORM_TASKS`, restart reason
  `X(FlashIo, "flash_io", Other)` in `PLATFORM_RESTART_REASONS`, and in `PLATFORM_KNOWN_STACKS`
  `X(cfg::kTaskFlashIo.name, cfg::kTaskFlashIo.stack_bytes, board_model::flash_proxy(board::kSpec.chip,
  cfg::kPsramStacks))`. Enumerator names are the product's choice; they are passed to `start()`.
- `setup()`: right after `supervisor::early_init()` and before the first task with a PSRAM stack,
  `if (flash_io::start(supervisor::Task::FlashIo, supervisor::RestartReason::FlashIo) && flash_io::kNeeded)
  supervisor::expect_task(supervisor::Task::FlashIo);`.
- `project_config.py`: `FLASH_DIRECT_ALLOWED`, dict `"<product path>" -> "<context>"` of the product's files that call
  `esp_flash_*` or `spi_flash_*` directly (internal stacks only); `{}` when none. The tree's own files are listed in
  `check_targets.py` (`_FLASH_DIRECT_ALLOWED`).
- A task that should get a PSRAM stack on a plain ESP32 sets `psram_stack` in its `TaskSpec` and the product's
  `cfg::kPsramStacks` is true for the board; on esp32 the SDK accepts it since panel.10
  (`CONFIG_FREERTOS_TASK_CREATE_ALLOW_EXT_MEM`). Mapping calls, socket `connect()` and direct flash driver calls stay
  off such a task (the existing checks).

