# Changelog

Keep a Changelog + SemVer. The first header is the version of this tree; a product's image carries its own version.

## [0.63.0] - 2026-12-04

### Summary
Task stacks in PSRAM on a plain ESP32 (op. 2026-12-04, Z-1014). On that chip every flash operation disables the cache
and asserts on a PSRAM stack, so the five esp_partition functions through which LittleFS and NVS reach flash are
wrapped at link time and, from a PSRAM stack, run by a new flash I/O task with an internal stack. SDK package
`esp32-3.3.8-h-panel.10` = `.9` with PSRAM task stacks, a core dump stack and PM profiling in the esp32 libraries;
esp32s3 unchanged. On an ESP32-S3 the wrappers pass every call on and no task starts. Checked: native tests, script
checks, one esp32 product env built against the local package. Not run on hardware.

### Added
- Flash I/O task (`src/core/flash_io`, contract section 32): started by the product in `setup()` where the board
  needs it (plain ESP32 with any PSRAM stack); a caller on a PSRAM stack waits for its result, at most the product's
  timeout, then the device restarts. From an interrupt, a critical section or before the task runs such a call is
  refused (logged once).
- `board_model::flash_proxy(chip, psram_stacks)` and the route function `lib/core/core_flash_route` with native tests.
- `check_targets.py`: every board env must link with the five `-Wl,--wrap=` flags of `[platform_common] build_flags`;
  direct `esp_flash_*` and `spi_flash_*` calls only in the listed files (`FLASH_DIRECT_ALLOWED` of the product).

### Changed
- SDK package panel.10, esp32 libraries: `CONFIG_FREERTOS_TASK_CREATE_ALLOW_EXT_MEM=y`,
  `CONFIG_ESP_COREDUMP_STACK_SIZE=1792` (a crash on a PSRAM stack keeps its core dump), `CONFIG_PM_PROFILING=y`.
- A product must add `${platform_common.build_flags}`, `cfg::kTaskFlashIo`, `cfg::kFlashIoTimeoutMs`, the `FlashIo`
  task, restart reason and stack row, the `flash_io::start()` call and `FLASH_DIRECT_ALLOWED` (contract section 32).

### Documentation
- `docs/contract.md` section 32 and the toolchain line; `docs/sdk-build.md` section 2e and the package table.

## [0.62.2] - 2026-12-04

### Summary
SDK package `esp32-3.3.8-h-panel.9` = `.8` with `CONFIG_SPIRAM_TRY_ALLOCATE_WIFI_LWIP=y` in the esp32 libraries
(op. 2026-12-04, Z-1014): Wi-Fi and lwIP allocations try PSRAM first on the plain ESP32. The esp32s3 libraries had
the option already and are unchanged, so an esp32s3 product is not affected. Checked: native tests, script checks,
one esp32 product env built against the local package. Not run on hardware; the internal RAM gained is not measured.

### Changed
- esp32: dynamic Wi-Fi and lwIP buffers go to PSRAM when it has room and fall back to internal RAM. On the plain
  ESP32 board the internal heap has about 103 KB free and about 56 KB of it is small allocations, much of them lwIP.

### Documentation
- `docs/sdk-build.md` section 2d and the package table.

## [0.62.1] - 2026-12-04

### Summary
The Ethernet PHY registers are no longer read every second: `net::phy_registers()` asks the net task for one read and
waits for it. The periodic read collided with the esp_eth link check on the MDIO bus of the internal EMAC
(`phy is busy`, then `read ANLPAR failed`, every 1.5 to 5 h on an ESP32 with a LAN8720, Z-1024). Checked: native
tests, script checks, two product envs (esp32 with LAN8720, esp32s3) built. Not run on hardware.

### Changed
- `net::phy_registers()` reads the 32 registers on request and blocks its caller up to two net task periods plus
  100 ms (contract section 7); before it returned the copy of the last periodic read at once.
- A PHY register read refused because the MDIO bus is busy is repeated once after 2 ms; only a second refusal fails
  the read.

### Documentation
- `docs/contract.md` section 7: `kPhyPeriodicRead` now means the product reads `phy_registers()`.

## [0.62.0] - 2026-12-04

### Summary
SDK package `esp32-3.3.8-h-panel.8` = `.7` with 802.11r (`CONFIG_ESP_WIFI_11R_SUPPORT`) and FreeRTOS tickless idle
(`CONFIG_FREERTOS_USE_TICKLESS_IDLE`) on esp32 and esp32s3 (operator 2026-12-04), and three run-time switches that use
them: roaming on or off, 802.11r fast transition, automatic light sleep. A product that calls none of them behaves as
on 0.61: roaming follows `kWifiRoamEnabled`, no fast transition, no light sleep. Checked: native tests, script tests,
two product envs (esp32s3 Wi-Fi, esp32) built against the local package. Not run on hardware; a fast transition
needs access points with 802.11r.

### Added
- `net::set_roaming(bool)`: roaming on or off while running, starting at `kWifiRoamEnabled`; refused without
  `kWifiReconnectByScan` (contract section 17).
- `net::set_fast_transition(bool)`, default off: the next connect sets `ft_enabled`, so a move to an access point
  of the same mobility domain authenticates by 802.11r instead of a full handshake; other moves stay as before
  (contract section 17).
- `cpu_clock::set_light_sleep(bool)`, default off: automatic light sleep through ESP-IDF power management with the
  station in modem sleep; refused on a board with an Ethernet interface (contract section 14).

### Changed
- SDK package pin `.7` → `.8` (`platformio_common.ini`, `custom_sdk_sha256`; `sdk/panel-sdkconfig.esp32`,
  `sdk/panel-sdkconfig.esp32s3`); `build_sdk.sh` builds `.8`.

### Documentation
- `docs/contract.md` sections 1, 14 and 17; `docs/sdk-build.md` section 2c.

## [0.61.3] - 2026-12-03

### Fixed
- A version set (`bin/<class>/<env>/<version>/`) or its ELF archive entry deleted by hand is written again by the
  next build of the same commit; before, an up-to-date link skipped the copy and `build_all.sh` reported FAIL.

## [0.61.2] - 2026-12-03

### Changed
- A core dump erase and every OTA chunk are counted as flash writes (`flash_writes`), so a product that checks a
  timing gap against the last flash write (e.g. a late input sample) names them instead of „no flash write”.

## [0.61.1] - 2026-12-02

### Fixed
- A core dump in an older format (fixed 20-byte header, e.g. a board's factory demo) is now recognised as foreign
  also when ESP-IDF reads its summary without an error. The IDF summary assumes a 24-byte header, so it misreads
  such a dump and returns an empty app SHA. The boot now reads the SHA from the dump's ELF note whenever the
  summary's SHA is empty or not hexadecimal. A summary with a hex SHA is used as before.

### Documentation
- `docs/contract.md`, foreign core dump: the note fallback also covers an empty summary SHA.

## [0.61.0] - 2026-12-02

### Added
- Build tiers: an env of a product's `board.ini` can set `custom_build_tier = 1|2|3` (no key = tier 1).
  `build_all.sh --tier N` builds only the envs with tier <= N and prints one `SKIP <env> tier <t> > <N>` line per
  skipped env. `build_all.sh --list` prints the selected envs and exits 0 without building. Without `--tier` every env
  builds as before, so a product that sets no tier is unchanged. A tier value other than 1, 2, 3, or a `--tier` value
  other than 1, 2, 3, ends with exit 2.

### Documentation
- `docs/contract.md` and `README.md`: the build tiers and their self-test `test/scripts/build_tiers/run.sh`.

## [0.60.2] - 2026-12-02

### Fixed
- A core dump in an older format (format 0x0100, e.g. left by a board's factory demo) now counts as foreign: when
  ESP-IDF cannot read the dump summary, the app SHA comes from the dump's ESP_CORE_DUMP_INFO ELF note. Before, such a
  dump stayed "unknown, not foreign" after the product was installed. The note name size is accepted with or
  without its padding (19 or 20), as older writers store it. The reason the summary failed is logged as a
  warning.

### Documentation
- `docs/contract.md`, foreign core dump: the SHA fallback from the ELF note.

## [0.60.1] - 2026-12-02

### Fixed
- Comments and the 0.60.0 changelog entry no longer name a product; `check_targets.py` in a product refused them
  ("product name, 0 allowed").

## [0.60.0] - 2026-12-02

### Summary
Two additive changes for the products (operator 2026-12-02): the page shell can show only the setup card during
first-run setup, and the supervisor tells a core dump of another image from a crash of the running one. Products that
do not use them work as before. Checked: native tests, page tests, script checks. Not run on hardware in this tree.

### Added
- Page shell: `setAccess()` takes an optional `setup` field. With `setup: true` the navigation, the bottom bar and the
  header access text and button are hidden and the page drops their room, so the first-run screen shows only the
  setup card.
  Without the field the shell behaves as before.
- `supervisor::coredump_foreign()`: true when the stored core dump was written by an image that never ran on this
  device under this product, e.g. a factory demo dump left before a USB install or a dump of the other product.
  A dump of the same product's previous version after an OTA update, or of a new image that crashed and was rolled
  back, is not foreign. The device keeps the last 4 images it booted in NVS (`plat_img`), written only
  when the running image changes. A foreign dump no longer names the crashed task. The start log names both SHA
  values once.

### Documentation
- `docs/contract.md`: the `setup` field of `setAccess()` (section 12.3) and the foreign core dump next to the crash
  retry.

### Plan
- Products adopt 0.60.0: they pass `setup` and ignore a foreign dump in their faults and status.

## [0.59.0] - 2026-12-01

### Summary
The zteBridge order format of the notifier uses fixed topics (operator 2026-12-01): the order goes to
`/internet/mc889/sms/send` and the answer is read from `/internet/mc889/sms/sent`, whatever the topic prefix setting
says. Checked: native tests, page tests, script checks. Not run on hardware in this tree.

### Changed
- zteBridge order format: fixed order topic `/internet/mc889/sms/send` and answer topic `/internet/mc889/sms/sent`;
  the prefix setting applies only to the generic format (`<prefix>/notify`, `<prefix>/notify/result`). Payload
  `{to, text, ref}` and QoS 1 unchanged. Stored settings keep their format and prefix.
- Notifier page: with the zteBridge format chosen the prefix field is hidden and the fixed topic shows read-only
  („Stały temat wiadomości”); the option reads „zteBridge (/internet/mc889/sms/send)”. The generic format is unchanged.

### Added
- `notify::answer_message(topic)`: whether an incoming MQTT message is a notifier answer, so a product that sorts
  incoming messages by topic hands zteBridge answers to the notifier (contract section 31).

### Plan
- Products adopt 0.59.0.

## [0.58.0] - 2026-12-01

### Summary
SDK package `esp32-3.3.8-h-panel.7` = `.6` with the FreeRTOS idle task stack at 1536 B instead of 1024 B on esp32 and
esp32s3 (operator 2026-12-01). An esp32s3 product image on `.6` stopped with `DebugException` in `IDLE0` during a long
display repair: the end-of-stack watchpoint of the idle task fired. Measured idle headroom on that device: 156 B
(`IDLE0`), 164 B (`IDLE1`); the task switch runs on the idle stack on top of the idle hooks (task watchdog,
`esp_pm_impl_waiti` with power management and its profiling on). Package built with `build_sdk.sh` in 16 min
(comparison report equal to `.6` apart from `CONFIG_FREERTOS_IDLE_TASK_STACKSIZE` on both chips; `sdkconfig.h` of both
kept variants: 1536); published as release `sdk-esp32-3.3.8-h-panel.7` of the SDK repository, sha256 `e078c1b8...`
checked after the download. Checked: native tests, script tests, `fixture-s3-n16r8` built against the package. Not run
on hardware.

### Changed
- SDK package pin `.6` → `.7` (`platformio_common.ini`, `custom_sdk_sha256`): the idle task of each core gets 512 B
  more stack, 1 KB more internal RAM on a dual-core chip (`sdk/panel-sdkconfig.esp32`, `sdk/panel-sdkconfig.esp32s3`).
- `build_sdk.sh`: package `.7`.

### Documentation
- `docs/sdk-build.md` section 2b: the reason for the larger idle stack.

### Plan
- Products adopt 0.58.0 (SDK package `.7`).

## [0.57.0] - 2026-12-01

### Summary
Checked by the script self-tests of this tree; no firmware code changed, not built for a device.

### Added
- Optional product exceptions of the rule against the operator's environment: a product may list, in its own build
  configuration and with a reason per entry, the literals its own files and its images may keep (for example a broker
  address a private build compiles in); entries that no longer match are errors, a public release scan ignores them,
  and without the lists nothing changes (contract section 11).

### Plan
Products that compile in private defaults list them with their next pin.

## [0.56.1] - 2026-11-30

### Documentation
- Shorter wording of the 0.56.0 documentation bullet.

### Plan
- The products adopt 0.56.1 in their next release.

## [0.56.0] - 2026-11-30

### Summary
Checked by the native tests and the script self-tests of this tree; not built for a device.

### Added
- Optional product hook for extra host names: a product may name host names besides its own that the DNS-rebinding
  guard serves (for example a name of a reverse proxy); without it nothing changes (contract section 4.1).

### Fixed
- Notifier with repeat "never": a fault still open and already notified that comes back with a new first-seen time
  after a restart is the same occurrence and sends no second message; after a recorded recovery it is a new
  occurrence and is sent.

### Documentation
- The set directory example of the contract and the comments and tests of the build scripts name two hardware
  revisions of one board.

### Plan
Products take the hook and the notifier fix with their next pin.

## [0.55.1] - 2026-11-29

### Fixed
- The comment of the ELF archive named a product; the shared tree names none (target check).

### Plan
Products take the archive with their next pin; the first build of each env fills it.

## [0.55.0] - 2026-11-29

### Summary
Tested by the self-tests of the build scripts; not built for a device.

### Added
- Every build keeps the firmware.elf of its version in `bin/elf/<the set's path below bin/>/` with its commit,
  outside the retention of 3 versions, so a core dump of any built version can be decoded later (contract, ELF
  archive).

### Plan
Products take the archive with their next pin; the first build of each env fills it.

## [0.54.2] - 2026-11-28

### Summary
Tested by the self-test of the public copy tool; not built for a device.

### Changed
- The public copy tool accepts `.zip` files (a product's small test archives). Like every binary file their content
  is not scanned, so the product checks them by hand.

### Documentation
- Public copy instructions: `.zip` among the allowed binary extensions.

### Plan
Products with test archives export them at the next public copy.

## [0.54.1] - 2026-11-28

### Summary
Tested by the self-test of the public copy tool; not built for a device.

### Changed
- A text named with `--allow-text` of the public copy tool is also left out of the address, path and NAS metadata
  checks, so a product's file walker may name the NAS metadata directory in quotes. The same word elsewhere, and the
  directory itself, still fail.

### Documentation
- Public copy instructions: `--allow-text` covers every text check.

### Plan
Products pass their quoted NAS metadata name with `--allow-text` at the next public copy.

## [0.54.0] - 2026-11-28

### Summary
Tested by the self-test of the public copy tool; not built for a device.

### Added
- The public copy tool takes `--allow-text <text>` (repeatable): every occurrence of that exact text (any case) is
  left out of the deny-list and user name scan, so a product can publish a contact address that holds the build
  machine's user name, which `--allow-word` cannot allow. The same value outside the text still fails.

### Documentation
- Public copy instructions: the `--allow-text` option.

### Plan
Products pass their public contact address with `--allow-text` at the next public copy.

## [0.53.2] - 2026-11-27

### Summary
Tested by the native tests and the tree scanner; not built for a device.

### Fixed
- Six comments and changelog lines named a consuming product; the tree scanner flagged them. They now say "the product"
  or give only the backlog id (`Z-983`).

### Documentation
- Two released bullets of 0.53.0 and 0.47.1 keep their content; only the product name in them became a neutral word.

### Plan
Public release of the stable line after the product pins this version.

## [0.53.1] - 2026-11-27

### Summary
Tested by the script self-tests and a dry run of the public copy; not built for a device.

### Fixed
- The scanner header and the public copy instructions named a product and its allowed word as the `--allow-word`
  example; the public copy of this tree refused them. The example is now generic.
- The public copy with `--strict` refused a product whose `.gitignore` or exclude file names the NAS metadata
  directory, although that rule keeps the metadata out. In those two files the finding is now a warning; anywhere
  else it still fails.

### Documentation
- Public copy instructions: generic `--allow-word` example; NAS metadata in ignore rule files.

### Plan
Fixes from the pre-release review in espPlatform; next the products pin 0.53.1.

## [0.53.0] - 2026-11-27

### Summary
Tested by the script self-tests; the page change was built and scanned in the product 1.32.4 (kc868-a2v3-n16r8, public
image); not checked on a device.

### Added
- The release scanner takes `--allow-word <word>` (repeatable), the same option and meaning as the public copy tool:
  a deny-list value equal to the word (any case) is not a finding, so a product can name a protocol or vendor word
  in its page text. The build machine's host and user names and the generic patterns stay checked.

### Changed
- The log toolbar class of the shared style sheet is `log-controls` (was `log-tools`): on a build machine named
  like that word the release scanner reported the class as the machine's host name. Products rename the class in
  their page markup with this pin.

### Documentation
- Public copy instructions and README: the scanner's `--allow-word` option.

### Plan
Fixes from the pre-release review in espPlatform; next the products pin 0.53.0.

## [0.52.0] - 2026-11-27

### Summary
Tested by native tests, the page tests under Node and the script self-tests; not built for a device, not checked on
a device.

### Fixed
- The notifier page wrote its sub-tab into the address only when it was mounted on the section itself; mounted on
  an element inside the section, „Kategorie powiadamiania” was never kept in the address. The page now takes the
  section id from the nearest enclosing section (review R-13).
- „Zapisz” on the notifier page did nothing, without a message, while a field of the hidden sub-tab was invalid
  (an emptied allowed-hours field, a repeat of 5 min): the browser blocked the submit on a field it could not show.
  The page now checks the fields itself, opens the sub-tab of the first invalid one and shows the browser's message
  there (review R-14).
- A test notification whose answer came too late for the page (503) could still be sent, and a second press then
  sent a second one. The notifier task now claims the request before it queues the test: a request not claimed by
  the limit is dropped and never sent; a claimed one gets a second wait for its answer, and no new test starts until
  it has ended (review R-19).
- An HTTPS notification (szybkisms.pl, Pushover) whose request header could not be set for lack of memory went out
  without it, e.g. without the token, and its 401 showed as a wrong token. Such an attempt now ends as one without
  connection and is retried like one (review R-18).
- A notifier settings save stored while a lock stayed busy answered „Zapisano” although the old values, and for the
  HTTPS channels the old token, stayed in use until a restart. It now answers that the settings take effect after
  a restart (review R-20).

### Documentation
- Contract section 31: the notifier page may be mounted on an element inside its section; the settings form validates
  in the page and opens the sub-tab of an invalid field.
- Contract section 31 and README: the request handoff library `notify_handoff` and the test route's wait; the
  pending save answer.

### Plan
Fixes from the pre-release review in espPlatform; next the products pin 0.52.0.

## [0.51.0] - 2026-11-27

### Summary
Tested by native tests, the page tests under Node and the script self-tests; not built for a device, not checked on
a device.

### Changed
- The zteBridge message format of the notifier exists only in a private build (the build with the startupPortal
  source flag): a public image sends only the generic notification on `<prefix>/notify`, has no format setting and
  no format select on the page, and holds no zteBridge topic or text. A format value stored by a private build is
  ignored once with a log line; a backup restore drops it. Private builds behave as before.
- The page takes the option texts of the format select from the status reply (`mqttFormats`).
- The release scan with `--public` fails on the zteBridge topics `/sms/send` and `/sms/sent`.

### Fixed
- With the zteBridge format chosen and no recipient, messages waited with the „recipientMissing” warning only on
  products that require a recipient; elsewhere they went out without a recipient and ended in a configuration
  fault. Now the zteBridge format always needs a recipient (review R-17).

### Documentation
- Contract section 31: zteBridge format only in a private build, `Config::zte`, `recipient_needed`.

### Plan
Notifier public release rules done (zteBridge format private only); next the products pin 0.51.0.

## [0.50.0] - 2026-11-26

### Summary
Tested by native tests; not built for a device, not checked on a device.

### Added
- The CPU load reply lists the power management locks in `clock.locks`: name, type, how many takes are held now,
  times taken, time held since boot and its share. Under the automatic clock it shows which lock keeps the CPU at
  its top clock.

### Documentation
- Contract section 18: the `clock.locks` array.

### Plan
Power management lock table in the status reply; next the products pin 0.50.0 and read the locks on a device.

## [0.49.0] - 2026-11-26

### Summary
Tested by native tests and the page tests under Node; not built for a device, not checked in a browser or on a
device.

### Added
- MQTT message format setting of the notifier: „Ogólny (<prefix>/notify)” or „zteBridge (<prefix>/sms/send)”, a
  select among the MQTT fields of „Ustawienia ogólne”. The message topic, payload and answer topic follow it at send
  time. Settings stored before keep the product's former fixed format as default.

### Changed
- The page texts of „Powiadomienia” moved to their own script `js/notify_texts.js`, loaded before `notify_view.js`;
  products add it to their page.
- Products add a tenth notifier key name (MQTT format) when they pin this version.

### Plan
Notifier stage 5 of 6 done, MQTT format chosen by the user; next the products pin 0.49.0.

## [0.48.1] - 2026-11-26

### Summary
Only tested by the page tests under Node and built; not checked in a browser or on a device.

### Fixed
- The help of the fault selection („i” of `CodesTitle`) was gone in 0.48.0: the sub-tab „Kategorie powiadamiania”
  has one heading „Wybór usterek” with that help above the three tables.

### Plan
Notifier stage 5 of 6 done, fault categories split; next the products pin 0.48.1.

## [0.48.0] - 2026-11-26

### Summary
Only tested by the page tests under Node and built; not checked in a browser or on a device.

### Changed
- The page „Powiadomienia” has two sub-tabs: „Ustawienia” and „Kategorie powiadamiania”. The tab is kept in the
  address (`#<section>/kategorie`) and works with the arrow keys. One save covers the fields of both tabs.
- The fault selection on „Kategorie powiadamiania” is three tables by the fault's default severity (critical,
  error, warning), each with its own heading and its own column sorting, by name by default.

### Removed
- The severity filter chips of the fault selection (the three tables replace them).

### Plan
Notifier stage 5 of 6 done, fault categories split; next the products pin 0.48.0.

## [0.47.1] - 2026-11-26

### Summary
Only built and tested by native and web tests; not run on a device.

### Fixed
- Saving on the page „Powiadomienia” failed with 413 („zbyt duże zapytanie”, once a reset connection) on a product
  with a large fault catalogue (a product, ~200 selectable codes). The page now sends only the fault rows that differ
  from their catalogue default (an empty list resets every code), and the settings route accepts a body sized for
  every selectable code changed (limit computed at build time from the product's catalogue).
- A code that is off by default is drawn off in the fault selection; the catalogue route lists `defaultEnabled`.

### Plan
Notifier stage 5 of 6 done, settings body fixed; next the products pin 0.47.1.

## [0.47.0] - 2026-11-26

### Summary
Only built and tested by native and web tests; not run on a device.

### Changed
- The notifier has one recipient for every severity and for the test message (operator order 2026-11-26, both
  products). It is a top-level settings key; the policy, the service and the page use it.
- Stored settings and backups without that key take the first valid recipient of critical, error, warning; the next
  save writes the new form.
- Consumers: a product adds `Keys::recipient` (last member) when it pins 0.47.0 and checks
  `static_assert(notify::keys_valid(kKeys))` (`docs/contract.md` §31 "One recipient").

### Removed
- The recipient of each severity (settings, page column) and the recipient field of the test (`POST` test takes `{}`).

### Plan
Notifier stage 5 of 6 done, one recipient added; next the products pin 0.47.0 and adopt the shared notifier.

## [0.46.0] - 2026-11-26

### Summary
The fault selection of the page „Powiadomienia” sorts by any column. Checked: page tests under Node. Not checked in
a browser or on a device; the layout fixes are checked only by reading the styles.

### Added
- Fault selection sorted by notification text by default; a click on a column header sorts by that column (code,
  text, default severity, sending, notification severity), a second click reverses the order. Unsaved choices and
  the severity filter stay.

### Fixed
- Allowed-hours fields were too narrow for `HH:MM-HH:MM` on a 360 px phone.
- A focused control of the notifier tables could stop under the sticky page header or behind the save bar.

### Plan
Notifier stage 5 of 6 done; next the products adopt the shared notifier, page and backup.

## [0.45.0] - 2026-11-26

### Summary
The notifier settings can go into a product's configuration backup. Checked: native tests; both fixture firmwares
(with and without the HTTPS channels) compiled and linked. No device, no product.

### Added
- Notifier settings export for a product backup: every setting in stored form, the channel tokens and number in
  clear, only for the backup file.
- Whole replace of the notifier settings from a backup: settings missing in the backup take their defaults; the same
  checks and refusals as a save from the page.

### Plan
Notifier stage 5 of 6 done; next the products adopt the shared notifier, page and backup.

## [0.44.1] - 2026-11-25

### Summary
Fix release. Checked: native tests; both fixture firmwares (with and without the HTTPS channels) compiled and
linked. No device, no product.

### Fixed
- Products without the HTTPS channels could not build the notifier.

### Documentation
- New fixture build `fixture-s3-n16r8-nohttps`: the fixture without the HTTPS channels, so the notifier is compiled
  both ways; the fixture's channel data moved to `fixture/https/`, which only `fixture-s3-n16r8` puts on the include
  path. Contract section 31 notes that a product without the channels calls `start_https()` only under
  `kHttpsChannels`.

### Plan
Notifier stage 5 of 6 done; next the products adopt the shared notifier and page.

## [0.44.0] - 2026-11-25

### Summary
Fifth stage of the shared fault notifier: one shared "Powiadomienia" page for every product with the notifier. No
product uses it yet and nothing in a product image changes. Checked: native tests, the Node tests of the page and
the preview page of the fixture (screenshots at 360, 820 and 1280 px, dark theme, logged in); the fixture firmware
compiled and linked. No device, no product.

### Added
- The notifier page: warnings, the state of the notification path, general settings, the severity table (a card
  per severity on the phone), the fault selection with a severity filter, the queue with the reason of each wait,
  the notification log and the test message. With the HTTPS channels also the channel choice, only the chosen
  channel's fields, the connection check and the gateway state with the end of its pause.
- What a product decides (allowed-hours windows per severity, the length budget, whether a recipient is required,
  log size, channels, key names and routes) reaches the page from the device's status answer, so the page has no
  copy of it.
- Protected values (tokens, user key, phone number) show only "ustawiony" or "nie ustawiony", have a "Usuń
  zapisany" switch, and the phone number is sent only when it was edited.
- Every text of the page can be replaced by the product; the field help comes from the product.

### Documentation
- Contract section 31 "Page", the page texts in 4.4 and the page classes in 12.5; README layout line.

### Plan
Notifier stage 5 of 6 done; next the products adopt the shared notifier and page.

## [0.43.0] - 2026-11-25

### Summary
Fourth stage of the shared fault notifier: the HTTPS channels szybkisms.pl and Pushover as an optional part, on in
one product and left out of the other. No product uses it yet and nothing in a product image changes. Checked:
native tests only (1278, all passing) and the tree checks; no firmware build, so the firmware part was never
compiled, and nothing was sent to the real gateways.

### Added
- Notifications through szybkisms.pl (SMS) or Pushover instead of MQTT, under the same policy: one recipient per
  channel, a 15-minute pause after the gateway was out of reach, the warning "gateway down" until a notification gets
  through, and the connection check of the settings page (credit or device count, never a secret).
- Channel settings: the chosen channel, the szybkisms.pl token, phone number, message type, sender and test mode,
  the Pushover token and user key. Tokens, the user key and the phone number are kept out of the settings file (in
  the device's protected store), are never logged and are shown only as "set" or "not set"; an empty field keeps a
  stored secret and a "clear" flag removes it. A settings file of an older build that still holds them has them moved
  at the first start.
- A product switch that leaves the whole HTTPS part out of the other product's image.

### Changed
- The phone number of szybkisms.pl is no longer shown to a logged-in viewer either: only whether it is set.

### Documentation
- Contract section 31 gains the HTTPS channels (switch, product header, keys, protected values, task, socket service,
  check route), section 30 the JSON text escaper, section 8 the three tuning constants; the product header table and
  the layout lines.

### Plan
- Notifier stage 4 of 6 done; next the page (0.44.0).

## [0.42.0] - 2026-11-25

### Summary
Third stage of the shared fault notifier: the settings, the stored files, the work in the product's MQTT task and the
four web routes. No product uses it yet and nothing in a product image changes. Checked: native tests only (1166,
all passing; changed lines 99.4 % / 94.3 % branches) and the tree checks; no firmware build, so the firmware part
was never compiled, and nothing was run on hardware or against a broker.

### Added
- Notifier settings as JSON under the product's key names: master switch, topic prefix, name, global daily cap,
  length budget, per severity the switch, recipient, one or up to four allowed-hours windows, gather window, repeat
  interval and daily cap, the per-fault selection and the "receiver answers" switch. A save changes only the fields
  sent; every refusal names its field with a Polish text.
- Stored settings and notifier state: written through a temporary file, a damaged file kept as `.bad` with defaults
  in use, a file that could not be read refuses every save until restart; a refused stored value keeps its default.
- Work in the product's MQTT task: policy step on a fault or settings change and every 15 s (only once the clock is
  set), delivery, saving, the answer topic to subscribe, the test notification, and the warnings for the product's
  health check.
- Web routes: status (settings with queue, log and warnings) and fault catalogue, open to every viewer once a
  password is set; settings and test notification need a login. A test without a topic prefix is refused as not
  configured.
- A place for a direct channel beside MQTT: while it is active it takes every notification and its log entries name
  the channel.

### Documentation
- Contract section 31 extended (web API, product header, runtime, routes, health hook, channel place), the product
  header table and the tuning constants; layout lines of `notify_api` and `src/notify/`.

### Plan
- Notifier stage 3 of 5 done; next the HTTPS channels (0.43.0), then the page (0.44.0).

## [0.41.0] - 2026-11-25

### Summary
Second stage of the shared fault notifier: sending the decided notifications over MQTT and keeping their log. No
product uses it yet and nothing in a product image changes. Checked: native tests only (1139, all passing; changed
lines 97.6 % / 91.1 % branches) and the tree checks; no firmware build, not run on hardware or against a broker.

### Added
- Notifier transport: one notification at a time on the broker with delivery acknowledgement, either the generic
  notification for any receiver (with every fault listed up to a product limit and the count of the rest) or the
  order of the home SMS gateway, chosen once per product. The receiver's answer is matched by its reference; a lost
  acknowledgement or a busy receiver is retried a minute later, at most three times; configuration errors, refusals
  and a silent receiver are never retried.
- Notifier service: runs the policy, queues the notifications, gives back the daily quota of a notification the
  broker never took, keeps the log of the last notifications with the receiver's answer, the state of the path and
  the warnings of the page (also "not configured" without a topic prefix), and saves all of it so a restart neither
  repeats nor loses a notification.
- Product choices for the notifier: the message contract, the reference prefix, the most faults listed in one
  message and the queue length; a setting for receivers that answer each notification.

### Documentation
- Contract section 31 extended (transport, service) and the layout line of the two libraries.
- Public export: a submodule whose path the exclude file matches (the coding-rule submodule `docs/coding-rules/`)
  leaves the public `.gitmodules` and gets no gitlink, instead of failing the export as unmapped.

### Plan
- Notifier stage 2 of 4 done; next the product settings, files and routes, then the page.

## [0.40.0] - 2026-11-25

### Summary
First stage of the shared fault notifier: the pure decision part (which notification goes when, with which text).
No product uses it yet and nothing in a product image changes. Checked: native tests only (1100, all passing; changed
lines 97.4 % / 85.9 % branches) and the tree checks; no firmware build, not run on hardware.

### Added
- Fault notifier policy library: from the active faults, the settings, the saved state and the time it decides the
  notifications to send, the waiting queue with its reasons and the warnings. Aggregation per severity with a gather
  window, allowed hours (up to four windows per severity, also over midnight and on DST days, in the device's time
  zone), repeat intervals, daily caps per severity and overall with the limit marker, joining lower faults to a
  message for the same recipient, optional recovery messages, the test notification and the undo of a message the
  channel did not accept. The saved state survives a restart without repeating or losing a message.
- Each product supplies its fault catalogue (code, default severity, short text, source, whether the admin may
  select it, and whether it is switched on by default), the message texts in its language and its fixed choices
  (number of windows, recovery messages, recipient required) as one constant.
- Message text kept safe for SMS: folded to plain letters, counted in GSM characters against the segment budget, the
  tail of a long list replaced by a short "and k more".

### Documentation
- Contract section 31 (fault notifier) and the layout line of the library.
- The shared coding rules are a git submodule (`docs/coding-rules`, rule set 1.35.0) instead of a pinned copy.

### Plan
- Notifier stage 1 of 4 done; next the transport and the notifier service, then the product settings and routes,
  then the page.

## [0.39.0] - 2026-11-23

### Summary
Shared helpers that the products kept as their own copies are now part of this tree (agreed between the products
2026-11-23). Behaviour of the shared code is unchanged. Checked: native tests (1031, all passing; changed lines
98.7 % / 94.4 % branches), the tree checks, the script tests and the fixture build; not run on hardware.

### Added
- Text helpers: UTF-8 checks and cuts that never split a character (also counted in browser string units), trimming
  of blanks with the ASCII set and with the browser's trim set, digit and hex tests, base64 with padding.
- Millisecond deadline and age helpers that stay right across the 49-day wrap of the millisecond clock.
- IPv4 text from the address word of the network stack and a strict parser of dotted addresses.
- An NVS handle that closes itself, and the erase of a whole NVS namespace for products.
- One call that sets the two security headers of a reply.
- A JSON writer into a fixed buffer that reports an overflow and escapes strings exactly like the browser.
- File replacement through a temporary file with every write and close checked, and removal of a temporary file left
  by an interrupted write.
- A public CRC-32.
- From the first product: uptime in seconds, the checked close of a written file, the consistent copy without a lock
  (seqlock), the retry gate and the request queue of TCP connects handed to the network task.

### Changed
- The shared code uses the new deadline helpers, header call, NVS erase and CRC-32 in place of its inline copies.

### Plan
- Products take 0.39.0 and drop their own copies.

## [0.38.0] - 2026-11-22

### Summary
Every page icon is an outline icon now, for every product. Checked: the shell tests and the style sheet tests; not
run in a browser or on hardware.

### Changed
- The 18 icons of the page shell (navigation, "Więcej", search, close, theme, lock) are outline icons from Lucide
  0.460.0 instead of the solid Font Awesome Free icons: a round stroke in the text colour, no fill. Sizes, icon names
  and the colour of the current navigation entry stay. A product that coloured an icon by its fill sets its colour
  instead. The shell script is 1.3 KB smaller gzipped (15 841 B instead of 17 144 B), the style sheet 0.1 KB larger.
- The icon licence is ISC (Lucide), with its notice beside the icons; no Font Awesome icon is left.

### Plan
- Products take 0.38.0.

## [0.37.2] - 2026-11-21

### Summary
A board without Wi-Fi no longer carries the Wi-Fi driver in its image. Checked: native tests, the build script
tests, the fixture board built with Wi-Fi (same RAM and flash use as 0.37.1) and once with Wi-Fi switched off (image
941 705 B instead of 1 376 573 B; the new build check fails on the old code); not run on hardware.

### Fixed
- A board without Wi-Fi linked the whole Wi-Fi driver (about 400 KB of flash, 8 KB of RAM): the Wi-Fi setup wizard
  called the station on every board. Those calls and the access point name of the wizard's reply are now left out
  on such a board; boards with Wi-Fi are unchanged.
- The full build now fails when a board without Wi-Fi links the Wi-Fi driver.

### Plan
- Products take 0.37.2.

## [0.37.1] - 2026-11-21

### Summary
The login bar at the bottom of the page on a short section, as wide as the cards; boards without Wi-Fi build again.
Checked: the bridge product's page tests and browser walk, screenshots at 390 and 1280 px; not run on hardware.

### Fixed
- The login bar no longer sits in the middle of the screen under the last card of a short section: it is at the
  bottom of the page (above the phone tab bar), and stays pinned while scrolling a long one. It has the width and side
  margins of the cards instead of the whole content area. Card and heading spacing unchanged.
- A board without Wi-Fi builds again: the network header no longer includes the Wi-Fi-only access point map; the
  access point list uses its own row type (`net::ApRow`, the same fields), and the target check now checks every
  shared file also for a board without Wi-Fi.

### Documentation
- No product names in the change log, the design record, the style sheet and its tests (the name rule of this tree);
  the names were missed because the name check runs only with the names file beside the repository.

### Plan
- Next: the products take 0.37.1.

## [0.37.0] - 2026-11-21

### Summary
Switches round again in every theme; a sixth theme Kryształ in the theme sheet. Checked: the style sheet tests and the bridge product's page tests and browser
walk; not run on hardware.

### Added
- Theme Kryształ (light, grouped lists, translucent header and tab bar, round controls and a green switch track) as
  the sixth mode of the theme sheet (optional for a product; without the sheet nothing changes).
- Tusz: hand-drawn ink frames of varying thickness around cards, windows, sheets and bars, brush outlines on buttons,
  brush underlines on fields and list rows, a brush stroke over the phone tab bar, a swipe under the current tab and a
  mark after the page heading; plain lines in forced colours and print.
- Tokens for the switch track that is on and the shadows of a chosen segment and of the switch knob, with defaults
  that keep the present look.
- Wi-Fi transmit power limit for the product (`net::set_tx_power`, contract section 28): applied by the network task
  on change and after an interface restart, the radio's own power while the configuration AP runs or no limit is set;
  a product that never sets a limit keeps its behaviour exactly.
- Per access point list of the last full Wi-Fi scan for any task (`net::ap_list`, contract section 29) and the BSSID and
  channel of the station's access point in the network status; a product that reads neither is unaffected.

### Changed
- The dialog's confirm button never reads a generic „OK”: without a label it reads „Potwierdź”, or „Zamknij” in a
  dialog without Cancel (page texts a product can replace).
- Calm look: the level tag of the log takes the calm label weight; the default look is unchanged.
- Switches have a fully rounded track and a round knob in every theme and look again (the calm look and Grafit had
  made them rectangular).

### Plan
- Next: the products take 0.37.0.

## [0.36.0] - 2026-11-21

### Summary
Firmware upload: the waiting text after an upload no longer shows seconds. Opt-in calm look and four navigation
icons. Themes Grafit and Tusz with an optional theme sheet. Checked: the shell page tests, the style sheet tests,
the bridge product's page tests and its browser walk (dark, light, Grafit and Tusz, axe); not run on hardware; the default look unchanged by test of the default values.

### Added
- Calm look (optional): a product that marks its page gets flat surfaces without glow, gradient, resting shadow or
  header blur, quieter weights, sentence-case table heads, small radii and from 960 px one visible title (the page
  heading). Without the mark the look is unchanged.
- Navigation icons for a project file, a bus waveform, notifications and a QR code.
- Two more themes, Grafit (warm dark, colour only for states) and Tusz (light paper and ink lines), and a theme sheet
  with all five modes behind the header button (optional for a product; without it the button keeps its cycle of
  dark, light and auto).
- Heading and figure face tokens with neutral defaults; keyboard focus keeps a visible ring in forced-colours mode.

### Changed
- After an accepted upload the page says only that it waits for the restart; the second counter is gone, since one
  status probe can wait up to its request timeout and the number stood still or jumped.

### Plan
- Next: the products take 0.36.0.

## [0.35.0] - 2026-11-20

### Summary
Page shell: optional collapsible navigation groups, a "needs attention" badge and a shared fault surface. Checked:
native tests, the shell page tests, the platform checks and a fixture build; not run on hardware.

### Added
- Navigation groups (optional): a product may group its sections; the side navigation and the "Więcej" list show
  collapsible groups, open by default as the product says, and the group of the page opened first; a badge inside a
  closed group shows as a dot on the group name. A section's place may follow the product's state.
- Navigation badge "!": a section can be marked as needing attention without a count.
- Fault surface: one shared look for a block that reports a fault, for the products to use instead of their own.

### Documentation
- TF-Bus receiver: the declaration setting of the DE fix is optional; a product may decide from the start-up read
  alone.

### Plan
- Next: the products take 0.35.0 for their navigation cleanup.

## [0.34.0] - 2026-11-20

### Summary
Public build support: release checks for absolute paths, NAS metadata and internal IDs, a public mode of the image
scanner and a strict mode of the public export. Checked: native tests, the platform checks and a fixture build; not
run on hardware.

### Added
- Release checks: absolute machine paths and NAS metadata directory names are reported like private addresses; a new
  check finds internal backlog and decision numbers.
- Image scanner: scans a whole directory (for example the application tree of a container image) and has a public
  mode that fails on startupPortal registration markers and, in the firmware, on internal backlog numbers.
- Public export: a strict mode for product exports, in which absolute paths, NAS metadata and private addresses fail
  instead of warning; private addresses stay allowed in named test fixture paths.

### Changed
- Ethernet: the log line about an unstable link no longer names an internal backlog number.

### Plan
- Next: the products take 0.34.0 for their public builds.

## [0.33.0] - 2026-11-20

### Summary
Optional choice for an unreadable stored administrator password. Checked: native tests and the platform checks; no
fixture build, not run on hardware.

### Added
- Login: a product may choose that a stored administrator password that cannot be read counts as not set, so the
  setup screen opens and the new password is written over the damaged one; one error line is logged. Without that
  choice nothing changes: the device answers "zapisane hasło jest nieczytelne" until the password can be read.

### Plan
- Next: the products take 0.33.0 and decide on the unreadable password.

## [0.32.0] - 2026-11-20

### Summary
AP map for the configuration AP, readable server errors and Wi-Fi diagnostics. Checked: native tests, the platform
checks and a fixture build; not run on hardware.

### Added
- Network: before the configuration AP starts, the channel survey also maps the access points in range (optional for
  products, size set by the product). While the AP runs the network list comes from this map without any Wi-Fi scan,
  and the Wi-Fi setup wizard joins the strongest access point of the chosen network directly; a network not in the
  map is joined by name.
- Wi-Fi setup wizard: the state read by the page names the stage (joining, address, saving, restart), the time left
  of it, the access point and its channel.
- Diagnostics: every Wi-Fi mode change and every radio scan (who ran it, how long, how many access points) is logged;
  once per boot one line shows what the Wi-Fi stack holds at start, every AP start shows its radio settings, and an
  optional line per minute shows the AP clients, their signal and the free memory.
- Server errors of the web server on API paths answer with a Polish text the page can show.

### Changed
- Wi-Fi setup wizard: the restart after storing comes at the latest 45 s after the store when the page never read the
  result (was 90 s).
- A scan returns the Wi-Fi mode to what the device needs when it ends.
- The page shows "urządzenie zgłosiło błąd (HTTP <n>)" for an error answer without a message.

### Fixed
- The wizard showed "HTTP 500" after „Połącz” though the trial had started: the answer 202 went out with a wrong
  status line.

### Documentation
- Contract section 27 (AP map, scan owners, Wi-Fi stack diagnostics, AP statistics, HTTP status lines, server error
  replies); sections 4.4, 17, 19, 25 and 26 updated. New check of sent HTTP status codes with its self-test.

### Plan
- Next: the AP map and the quiet setup confirmed on hardware with a product build.

## [0.31.0] - 2026-11-20

### Summary
Wi-Fi setup wizard on the configuration AP. Checked: native tests, the platform checks and a fixture build; not run
on hardware.

### Added
- Wi-Fi setup wizard (optional for products): on the configuration AP the page can try a network and its password;
  the device connects with them while the AP stays on, stores the network only when the connection got an address,
  then shows the result and restarts into the new network. A wrong password, a network out of range, no address and
  a timeout are reported separately and the previous settings stay. New restart reason "Wi-Fi setup".

### Changed
- Network: setting the first administrator password on an open configuration AP no longer restarts the AP; its key
  applies at the next AP start, so the phone or computer doing the setup stays connected. A later password change
  still restarts the AP with the new key at once.
- Login: a successful setup, login or password change logs how long the password hash and the product step took.

### Plan
- Next: the Wi-Fi setup wizard confirmed on hardware with a product build.

## [0.30.0] - 2026-11-20

### Summary
Firmware marker at the start of the image. Checked: script unit tests, the flash set self-test and a fixture build;
not run on hardware.

### Changed
- Build: the firmware marker moves to the custom application description right after the application description at
  the start of the image; its content is unchanged, so older flashing scripts still find it. The build fails when the
  marker is not within the first 4096 bytes of the image and prints its offset otherwise.
- Flashing: the USB board check reads the first 4096 bytes of the application the device actually boots (chosen from
  its OTA data) instead of the whole image, about a second instead of 45 s; an image built before this version is read
  once in full as before. One line names the checked slot and the path taken.

### Plan
- Next: the fast board check confirmed on hardware with a product build.

## [0.29.0] - 2026-11-20

### Summary
Configuration AP on a quiet channel. Checked: native tests and the platform checks only; not run on hardware.

### Added
- Network: before the configuration AP starts, a short scan of every channel picks the least used of channels 1, 6
  and 11 by the strength and overlap of the networks heard; the choice or the reason for the default channel is
  logged. Products must add the switch `kApChannelSurvey` (off = always the default channel, as before; contract
  section 25).

### Changed
- Network: the AP start line names the channel the AP runs on.

### Plan
- Next: channel choice checked on hardware next to a busy router.

## [0.28.0] - 2026-11-20

### Summary
Web lines of configuration-AP clients. Checked: native tests and the platform checks only; not run on hardware.

### Added
- Web: the log shows each web connection and request of a configuration-AP client and the device's answer (session
  accepted or refused for want of a free web session, each request's method, path, Host and allow/redirect/refuse),
  at most 8 lines per client address per AP run, then one line saying the rest is suppressed until the AP restarts;
  never queries, bodies or cookies (contract section 24).
- Network: the status snapshot counts the configuration AP starts since boot.

### Plan
- Next: AP clients that cannot open the page checked against these lines on hardware.

## [0.27.0] - 2026-11-20

### Summary
AP name suffix chosen by the product; AP client signal in the log. Checked: native tests and the platform checks
only; not run on hardware.

### Added
- Network: a product may give the configuration AP its own name suffix (1-4 letters or digits) instead of the last two
  bytes of the MAC; without it the name stays as before. A changed suffix applies at the next AP start; an invalid one
  is refused with one warning and the MAC suffix is used (contract section 4.5).
- Network: the AP client log shows each client's signal strength (RSSI in dBm) on connect and address lines, and the
  last known value on drop, leave and wrong-password lines (`RSSI ?` when unknown), to tell a weak radio path from
  other failures (contract section 24).

### Plan
- Next: product feedback on the AP name hook; AP client failures checked against the signal on hardware.

## [0.26.0] - 2026-11-20

### Summary
Flash set (codingRules 1.27.0): every published build set is complete for a USB write, with the write options in its
image list and an `upload.sh` that flashes it from any directory through the shared flashing script and the product's
own esptool. Checked: script tests and the self-test against a fake esptool only; not built from this tree, not run on
hardware.
AP client log (operator 2026-11-20). Checked: native tests and the platform checks only; not built for a board from
this tree and not run on hardware.

### Added
- Flash set writer: each set gets an `upload.sh` that flashes that very set from any directory
  (`upload.sh --port <port> [--baud <rate>]`) with all checks of the shared flashing script, and a completeness check
  of the set; with a self-test against a fake esptool.
- Network: while the configuration AP runs, the log shows each client: connect, address, normal leave, drop with its
  reason and wrong password; repeated attempts of one client become one summary line per minute. The AP start line now
  says first whether the AP runs WITH or WITHOUT password.

### Changed
- USB flashing: the image list of a set may start with a line of write options (flash mode, frequency, size), and
  image paths must stay inside the set (no absolute path, no "..").
- Every published build set is a flash set: the image list starts with the flash mode, frequency and size the build
  used, the set holds `upload.sh`, and `FLASH_USB.txt` describes exactly that set (assets only on boards with assets,
  no version numbers of a product); the build fails when a set is incomplete (contract section 1).
- USB flashing ends with exit code 2 when the port is not given or missing or esptool is not found (1 stays for a
  refusal or a failed write); its error lines go to the standard output next to esptool's.

### Fixed
- USB flashing uses the esptool of the product's own PlatformIO installation (then one on the PATH), never the one an
  editor manages; esptool's messages are shown as they come, also when it fails.
- USB flashing: a new, erased board is written without demanding an erase of everything; only user data already on
  the device counts as data that a moved partition would lose.

### Documentation
- Contract section 1: the flash set (content, image list grammar, `upload.sh` usage and exit codes, esptool lookup);
  README and the project checks name the two new test commands.
- Contract section 24: the AP client log (lines, levels, collapsing of repeats).

### Plan
- Products adopt 0.26.0, flash from the set with `upload.sh --port` and record on hardware which lines a wrong
  password brings.

## [0.25.1] - 2026-11-18

### Fixed
- Memory page: the task stack list shows every task of the product's list; it had 12 rows and left out the last task
  of a longer list. Checked: native tests, the platform checks; not built from this tree.

### Plan
- Products adopt 0.25.1 with 0.25.0.

## [0.25.0] - 2026-11-18

### Summary
Direct MQTT sender for the products (operator 2026-11-18): esp-mqtt sent queued QoS 0 messages at one per second and
deleted those older than 30 s, so a product sending its whole state got about 30 messages out. The new optional module
writes them straight to the socket from a task of its own. Checked: native tests (the queue), the platform checks. Not
built for a board from this tree and not run on hardware.

### Added
- Network: `mqtt_send`, a task and a byte-bounded queue that publish QoS 0 messages directly (contract section 23).
  Optional: a product that does not start it is unchanged.

### Changed
- Supervisor: twelve watchdog task slots instead of ten, for the sender's task (RtcDiag layout 11): the crash report
  kept in RTC memory by an older version is dropped once at the update.

### Plan
- The product that asked for it adopts 0.25.0; the others may move their QoS 0 sending to it.

## [0.24.0] - 2026-11-18

### Summary
A product can key its configuration AP with the administrator password without storing that password: the shared
login hands the proven password to a new product hook, and the AP name is readable from any task. The login and the AP
behave as before; a product that derives nothing defines the hook empty. Checked: native tests, the platform checks.
Not built for a board from this tree and not run on hardware.

### Added
- Login: product hook `auth_password_known`, called with the password after a successful setup, login and password
  change (contract 4.1). Every product must define it (empty when unused).
- Network: `net::ap_ssid()`, the configuration AP name for any task (contract 4.1).

### Plan
- The product that asked for the hook adopts 0.24.0; the others add the empty hook at their next pin.

## [0.23.1] - 2026-11-17

### Summary
Quieter log of the web server (operator 2026-11-17). Checked: native tests, build of the fixture targets. Not run on
hardware.

### Changed
- Web server: closing an idle or overdue browser connection no longer logs the info line `overdue client fd N shut`;
  only a failed close is logged (warning `overdue client fd N: shutdown errno E`).

## [0.23.0] - 2026-11-16

### Summary
Shorter memory page (operator 2026-11-16). Only the page (`web/`) changes, no firmware code. Checked: page script
tests (2 new), native tests, script tests. Not run in a browser from this tree and not on hardware.

### Changed
- Memory page, RAM and PSRAM cards: the 12 largest blocks are listed by name; the smaller ones share one row
  „Pozostałe zgłoszone (mniejsze)” with their count and total size. New page text `memSmall`.
- Memory page: the flash card and the start-up memory card are folded and closed when the page opens; a refresh
  keeps the fold the way the user left it. New style `details.mem-fold` (contract 12.5).

### Plan
- Products adopt 0.23.0.

## [0.22.1] - 2026-11-16

### Summary
Memory page without the note about a partly filled block registry (operator 2026-11-16). Only the page (`web/`)
changes, no firmware code. Checked: page script tests, native tests, script tests. Not run in a browser from this
tree and not on hardware.

### Removed
- Memory page: the message „Część bloków nie trafiła do rejestru (…) – są w „Pozostałe”.” and its page text
  `memRegistryPartial`. Those blocks stay counted in „Pozostałe”. The note „Rejestr bloków jest niedostępny” stays.

### Plan
- Products adopt 0.22.1.

## [0.22.0] - 2026-11-16

### Summary
Advanced view of the page shell (operator 2026-11-16): one switch, "Tryb zaawansowany", under the last entry of the
side navigation and in the "Więcej" sheet, hides what a product marks as advanced. The mechanism is shared; each
product chooses alone what it hides. Opt-in: a product that does not ask for the switch sees no change. Only the
page (`web/`) changes, no firmware code. Checked: page shell tests (92, 16 new), the other page script tests, 787
native tests, script tests.
Not run in a browser from this tree and not on hardware.

### Added
- Page shell: the advanced view. A product that passes the `advancedMode` hook gets the switch; it marks sections
  (`advanced: true`) and page elements (`data-advanced`) that show only while the switch is on. The choice is kept
  per browser and changes nothing on the device: no request, no restart. Turning it off on an advanced section goes
  to the first section. A product may start with the advanced view on (`defaultOn`). New page text `shellAdvanced`
  (contract 12.3).

### Plan
- Products adopt 0.22.0 where they want the advanced view.

## [0.21.0] - 2026-11-16

### Summary
SDK package `esp32-3.3.8-h-panel.6` = `.5` with ESP-IDF heap task tracking off again (`CONFIG_HEAP_TASK_TRACKING`
at its base value, operator 2026-11-16). The `.5` patches did not remove the deadlock: an esp32s3 product image on
`.5` hung with the interrupt watchdog at about 8% of starts and once during work. Its core dump shows core 1 in
`esp_lcd_new_i80_bus` -> `heap_caps_calloc` -> `heap_caps_aligned_alloc_base` -> `heap_caps_update_per_task_info_alloc`
-> `create_new_task_stats_entry` -> `create_new_heap_stats_entry` -> `multi_heap_malloc` -> `multi_heap_internal_lock`:
inside the tracking lock (a critical section, interrupts off) it spins forever on the PSRAM heap lock
(`InterruptWDTTimoutCPU1`). Other hangs of that image left the panic handler itself stuck (saved PC in
`_DoubleExceptionVector`, `panicHandler` / `panic_enable_cache`). The same option hung every `.4` image. Package
built with `build_sdk.sh` (comparison report equal to `.5` apart from the two heap tracking keys; sdkconfig of both
chips: `CONFIG_HEAP_TASK_TRACKING` not set); published as release `sdk-esp32-3.3.8-h-panel.6` of the SDK repository,
sha256 `76d7f4c5...` checked after the download. Checked: 787 native tests, script tests, `fixture-s3-n16r8` built
against the package (no `heap_caps_update_per_task_info*` in the ELF). Not run on hardware.

### Changed
- SDK package pin `.5` → `.6` (`platformio_common.ini`, `custom_sdk_sha256`). esp32s3 only: override
  `CONFIG_HEAP_TASK_TRACKING=y` removed from `sdk/panel-sdkconfig.esp32s3`. Nothing in this tree calls
  `heap_caps_get_per_task_info`; a product that does gets no data.
- `build_sdk.sh`: package `.6`. The ESP-IDF patches stay applied (upstream fixes, without effect with tracking off);
  `CONFIG_HEAP_TRACK_DELETED_TASKS` stays in `kDerivedKeys` as release history.

### Fixed
- `build_sdk.sh`: the ESP-IDF fetch no longer recurses into submodules; a newer upstream commit named an
  `esp_wifi/lib` commit its remote did not serve yet and the fetch failed. The pinned submodules come from the
  following `submodule update` as before.

### Plan
- Products adopt 0.21.0 (SDK package `.6`).

## [0.20.0] - 2026-11-15

### Summary
Old image versions are removed after a successful build: each target keeps its 3 newest versions, the current one
and the versions listed as running on a device. Checked: script tests only; no firmware built.

### Added
- Build output retention in the shared copy step (`docs/contract.md`, bin layout): `keep.txt` per target directory
  for versions on devices, `PLATFORM_BIN_KEEP_ALL=1` to keep everything, one line per removed version.

### Plan
- Products take 0.20.0 and drop their hand pruning of `bin/`.

## [0.19.0] - 2026-11-15

### Summary
A flash write counter shared by the products: how often and how much each writer writes to flash, and which wrote
last. Checked: native tests and the tree's checks; no firmware built, not run on hardware.

### Added
- Flash write counter (`docs/contract.md` section 22): `flash_writes::note()` at each write site, `fill()` for the
  status reply, `last_write()` for stall reports; the platform counts its own writes (boot marker, product switch,
  storage format).

### Plan
- Both products count their writers and show the table in their status reply.

## [0.18.0] - 2026-11-15

### Summary
Wi-Fi roaming finds a much stronger access point of the same network also when the signal is fair, and a station
link lost for long ends with a restart. A third product takes this tree. Checked: native tests and the fixture build;
not run on hardware.

### Added
- Periodic roam scan: `cfg::kWifiRoamPeriodicMs` (0 off) scans this long after the link came up or the last roam scan,
  whatever the signal, and moves by the same margin (`docs/contract.md` section 17).
- Restart after a long station link loss: `cfg::kWifiLinkLossRestartMs` (0 off), only after the link was up once; a
  configuration AP client postpones it; new platform restart reason `WifiLost` (`wifi_lost`, class `Other`, section 2).
- Both are new required `cfg` constants: a product adds them to `app/app_config.h` (fixture: 0, the old behaviour).

### Documentation
- Consumers: three products take this tree.

### Plan
- The third product adopts the tree (contract sections 1-12).

## [0.17.1] - 2026-11-15

### Summary
Builds run independently of the PlatformIO of the IDE: the VS Code extension replaced the shared Arduino 3.3.8
framework with an Arduino 2.x one during a build (seen 2026-11-15). Checked: script self-tests and the tree's checks;
no firmware built, not run on hardware.

### Changed
- New shared helper `scripts/lib/pio_env.sh`: each product builds with its own PlatformIO core, a pinned pio 6.1.19 in
  its own venv and a single-run lock under `$HOME/pio-build/<product>` (`docs/contract.md` section 1); `~/.platformio`
  stays the IDE's.
- `build_all.sh` and `coverage.sh` use it (gcovr installed into the same venv); the product names its environment in
  `project_config.PIO_PRODUCT`. The core dump tool finds gdb in the core of `PLATFORMIO_CORE_DIR`.

### Plan
- Products source the helper in their build and test scripts.

## [0.17.0] - 2026-11-15

### Summary
The CPU load object of `cpu_load::fill_cpu()` carries the time per CPU clock since boot, read from the power
management statistics that ESP-IDF counts in esp32s3 images since SDK package `esp32-3.3.8-h-panel.4`. The parser and
the JSON are covered by native tests (format taken from ESP-IDF v5.5.4, not captured on a device); the device part is
only checked statically, not built and not run on hardware.

### Added
- `"clock"` in the CPU load object: time since boot and, per power management mode (`APB_MIN`, `APB_MAX`, `CPU_MAX`,
  `SLEEP` with light sleep), its clock in MHz, its time in ms and its share in per mille (`docs/contract.md` section
  18). Absent on esp32 images (no profiling in the SDK package) and when the statistics cannot be read (one warning
  per boot).

### Documentation
- Public copies use the internal version numbering and take only stable versions (public-release.md).

### Plan
- Products render the time per clock on their CPU card.

## [0.16.0] - 2026-11-15

### Summary
Preparation for publishing this tree as source-available code. The startupPortal registration is now a build switch
that is off unless a private build turns it on, and the tree names no product, owner or local path in its checks.
Checked: native tests, script self-tests, the target and clean checks with the fixture. No firmware built, not run on
hardware.

### Added
- Public copy without history: `scripts/release/make_public.py` exports the tracked tree of a git ref into a separate
  repository, drops the paths of the repository's exclude file (`public-exclude.txt` here), points submodules at their
  public copies, checks licence, file sizes, binaries, agent files and the deny-list, and adds one commit per release
  (`docs/public-release.md`).

### Changed
- startupPortal registration off by default (op. 2026-11-02: a public image has it off and its code not compiled in).
  A build turns it on with the source flag `PLATFORM_STARTUP_PORTAL=1`, set from its own environment (for example
  `PLATFORMIO_BUILD_SRC_FLAGS`), never in a tracked ini file; the target check refuses it there. Without it the
  registration code is left out, its settings fields are no longer required and the device answers no portal vhost.
  A product that keeps the registration builds with the flag and keeps its portal settings, status fields and page
  under the new switch (contract section 21).
- The clean check takes the forbidden names from a names file outside the tree (`ESP_PLATFORM_NAMES`, `--names`, else
  `esp-release-names.txt` beside the repository directory); without one the name rule is skipped and reported.
- The release scanner has no absolute deny-list path: `--denylist`, `ESP_RELEASE_DENYLIST`, else
  `esp-release-denylist.txt` beside the product's repository directory.
- Vendor name removed from comments, docs and test data; no behaviour change.

### Removed
- Product and owner names and the local deny-list path from the contract, the checks and their self-tests.

### Documentation
- `docs/sdk-build.md`: what the SDK package changes against the stock one, how to rebuild it, check its sha256, use a
  self-built package, and the licences of its main components.
- Contract section 21 (startupPortal switch); section 1 (deny-list option).
- `LICENSE`: PolyForm Noncommercial License 1.0.0 with the required notice; README section "License".

### Plan
- Publishing stage: switch, names, licence and exporter done; products adopt 0.16.0.

## [0.15.1] - 2026-11-15

### Summary
SDK package `esp32-3.3.8-h-panel.5` = `.4` plus three ESP-IDF `release/v5.5` fixes of heap task tracking
(operator, 2026-11-15: keep the tracking, fix the SDK). The 0.14.0 note "allocating with the scheduler suspended
crashes, none of this tree or the products does" was wrong: ESP-IDF's own task watchdog reconfiguration frees memory
inside a critical section, and with `.4` the tracking lock (a mutex) blocked there, so every image with `.4` hung at
boot (the other product's 0.14.16 on a KC868-A2v3: interrupt watchdog, rollback to the previous image). Images of the
bridge product on 0.14.0 or later are most likely affected too (hypothesis, not run). Package built with
`build_sdk.sh`, sdkconfig of both chips identical to `.4`; published as release `sdk-esp32-3.3.8-h-panel.5` of the
SDK repository, sha256 checked after the download. Not run on hardware.

### Fixed
- SDK package pin `.4` → `.5` (`platformio_common.ini`, `custom_sdk_sha256`).
- `build_sdk.sh`: package `.5`; ESP-IDF patches kept in this tree (`scripts/build/sdk_patches/esp-idf-v5.5.4/`) are
  applied in order before the build: the tracking lock becomes a critical section (upstream 0ffb79d3), the usage
  count on reallocation is corrected (ce82719e, b475fda9); a3c4103f (test only) is needed for 0ffb79d3 to apply.
  A patch that does not apply stops the build. The built libraries report the ESP-IDF version `v5.5.4-dirty`.

### Plan
- Both products adopt 0.15.1 (SDK package `.5`).

## [0.15.0] - 2026-11-14

### Summary
An env can place its build sets in a directory of its own below `bin/<variant>/`, so one board can carry two builds
side by side (e.g. two hardware revisions of one board). Build scripts only, no firmware
change; an env without the new option is unchanged. Checked: the script tests of this tree. Not run on hardware.

### Added
- `custom_bin_path` in an env's `board.ini`: its sets lie in `bin/<variant>/<custom_bin_path>/<version>/`
  (contract section 1). Every producer and consumer of the sets follows it: the build copy with its commit guard and
  `current`, the USB and OTA flash scripts, the symbol check, the ELF comparison (a baseline built before the option
  is still found under the env name) and the release scan. A path that is not plain names, names a version,
  `current` or `CURRENT.txt`, or is shared by two envs stops the build.

### Plan
- Both products adopt 0.15.0; the bridge product builds its RS-485 board in two set directories.

## [0.14.0] - 2026-11-13

### Summary
SDK package `esp32-3.3.8-h-panel.4` (operator, 2026-11-13). Built and compared with `build_sdk.sh` (differences only
the overrides and their aliases), published as release `sdk-esp32-3.3.8-h-panel.4` of the SDK repository,
sha256 checked after the download; the bridge product's firmware `esp32s3-devkit-n16r8` built with it. Not run on
hardware.

### Changed
- SDK package pin `.3` → `.4` (`platformio_common.ini`, `custom_sdk_sha256`). esp32s3 only, esp32 unchanged:
  `CONFIG_PM_PROFILING` (time per power management mode, read by `esp_pm_dump_locks`),
  `CONFIG_MBEDTLS_EXTERNAL_MEM_ALLOC` (a TLS connection no longer takes about 40 KB of internal RAM),
  `CONFIG_SPIRAM_ALLOW_BSS_SEG_EXTERNAL_MEMORY` (`EXT_RAM_BSS_ATTR` places a static object in PSRAM),
  `CONFIG_HEAP_TASK_TRACKING` (`heap_caps_get_per_task_info`; allocating with the scheduler suspended crashes, none
  of this tree or the products does), `CONFIG_LWIP_TCP_WND_DEFAULT` 11520 and `CONFIG_LWIP_TCP_SND_BUF_DEFAULT` 11488
  (5760 / 5744 capped a transfer at about 148 KB/s at a 39 ms round trip).
- `build_sdk.sh`: package `.4`; derived keys of the new overrides (`CONFIG_MBEDTLS_INTERNAL_MEM_ALLOC`, the
  `CONFIG_ESP_ALLOW_BSS_SEG_EXTERNAL_MEMORY`, `CONFIG_TCP_*_DEFAULT` aliases, `CONFIG_HEAP_TRACK_DELETED_TASKS`).

### Plan
- Both products adopt 0.14.0; the CPU card reads the time per clock in the automatic mode (next minor).

## [0.13.1] - 2026-11-12

### Summary
The card title band is visible in both themes, as the bridge product's band (request R-24, operator 2026-11-12).
Look only, no API change. Checked: style sheet tests, page tests, tree check, both products' page tests on this tree.
Not run on hardware.

### Changed
- Card title band and the summary of a „Jak to działa” card on the new token `--band` (dark `--cover`, light
  `--well`; the white band did not show on the light card), a 1 px `--rule` below instead of `--rule-soft`, 14 px
  vertical padding and `--gap` before the content.

### Plan
- Both products adopt 0.13.1.

## [0.13.0] - 2026-11-12

### Summary
The shared page takes the shape, density and components of the bridge product's service page (request R-23, op.
2026-11-12); the palette, the font stack and the light theme's colours stay. No API change. Contract §12 names the
routes the shared scripts call by themselves, for a consumer that serves only the page (12.8). Checked: style sheet
tests (24 → 28), page tests, tree check, both products' page tests on this tree. Not run on hardware.

### Changed
- Radii 8 px (controls) and 14 px (cards), card padding 16 px (24 px from 760 px), gap 16 px, header 70 px from
  960 px on a blurred fill, side navigation 250 px with 44 px links and an inset accent rule on the current link,
  content column 1240 px, `--well` `#0b121c`, `--rule-strong` `#334258`.
- Cards on a gradient fill with the standard rule and a resting shadow (`--card-shadow`); the page has a backdrop
  glow (dark theme).
- Buttons: the secondary button is filled (`--button*`), the danger button filled (`--danger*`) instead of an
  outline; field labels 12 px, weight 750.
- Toasts: success on `--toast-ok`, error on the fault wash with a fault rule.

### Added
- `.page-head`: eyebrow, page title (`--fs-page` 30 px from 960 px), lead line and actions above a section's cards.
- Tokens `--fs-page`, `--backdrop`, `--housing-fill`, `--card-shadow`, `--head-fill`, `--nav-current`, `--button`,
  `--button-rule`, `--button-ink`, `--danger`, `--danger-rule`, `--danger-ink`, `--toast-ok`, `--toast-ok-rule`,
  `--toast-ok-ink`, dark and light, with the measured contrast in `web/design.md`.
- Contract 12.8: a consumer that serves only `web/`, and the API routes of each shared script.

### Plan
- Both products adopt 0.13.0 and delete their own rules the platform now holds.

## [0.12.1] - 2026-11-11

### Summary
The log view stays quiet while the firmware is being sent or the device restarts (operator, 2026-11-11). Checked:
log view page tests (7 → 10), the tree check. Not run on hardware.

### Fixed
- During a firmware or assets upload and the wait for the restart the log is not read, so „Nie udało się odczytać
  dziennika: most nie odpowiada” no longer appears under the upload's own progress and waiting messages; a read that
  was already on its way when the upload began fails quietly too.

### Plan
- Stage "interface review 2026-11-11": both products adopt 0.12.1.

## [0.12.0] - 2026-11-11

### Summary
Shared parts of the interface review of 2026-11-11 (op. 2026-11-11: this tree may change now; one shared skin for
both products). Checked: native tests (749 → 756), page tests (log view 7 new, shell 76, page texts 13), style sheet
tests (19 → 24), script self-tests, the target check and one product's images built. Not run in a browser, nothing
tested on hardware: "sync now" and the log clock are device-only and only built.

### Added
- "Synchronizuj teraz": a logged-in user can ask the device to ask its time server again at once; the network task
  does it, the page learns the result from the time of the last synchronisation.
- The device time for the product's status: whether the clock is set, who set it last (time server, board clock, the
  controller, kept over a restart, nobody), the local time, the current time and the time of the last answer of the
  time server.
- The log shows the date and time of every entry when the device clock is set (also in the saved file, with
  milliseconds); without a set clock it keeps the seconds since start and says so above the list.
- Shared looks for the blocks of a page: a card title on its own band across the card, a table head on a band, and
  one folded "Jak to działa" card with a chevron before its title, closed until opened.

### Changed
- The count on a pressed filter chip is readable again: a light pill with the blue figure instead of a dim dark
  figure on blue; a product's own count style no longer changes it.
- The help mark beside the text of a save bar sits in the middle of the text lines.
- The memory tables have a head band and keep their first and last column off its edges.

### Plan
Stage "interface review 2026-11-11": shared parts in 0.11.0 and 0.12.0; next: both products adopt 0.12.0.

## [0.11.1] - 2026-11-11

### Changed
- The shared SDK package is now `esp32-3.3.8-h-panel.3`: built with IP forwarding off, so a client of the open
  configuration access point can no longer reach the device's station network. No other SDK setting changed.

### Plan
Stage "interface review 2026-11-11": shared parts in 0.11.0, SDK package panel.3 in 0.11.1; next: both products adopt 0.11.1.

## [0.11.0] - 2026-11-11

### Summary
Items of the interface review of 2026-11-11 that both products take from the shared tree. Checked: page tests of the
shell (69 → 76), native tests (735 → 749), the script self-tests, the target check and the fixture image build.
Not run in a browser, nothing tested on hardware: the load averages and the DHCP flag are device-only and only
built.

### Added
- The login sheet shows that the password is being checked: the button turns into "Logowanie…" with a spinner and
  cannot be pressed again, the password field cannot be edited meanwhile; a refused login puts both back with its
  error.
- A product can show one login bar at the bottom of a page that holds change controls while nobody is logged in:
  lock icon, its title and line, and a "Zaloguj się" button that opens the login; it hides after the login and while
  unsaved changes wait in a save bar.
- Each core's load also as averages over the last 1 minute, 15 minutes and 1 hour (shorter since start), measured
  always in the background with a light once-a-second read, not only while the page is open.
- The TF-Bus module rows tell each module's longest reply time over the last hour and how many replies were timed
  or too fast to time.
- The network state tells whether the device's address came from DHCP.

### Plan
Stage "interface review 2026-11-11": shared parts in 0.11.0; next: both products adopt 0.11.0.

## [0.10.7] - 2026-11-11

### Summary
Build fix for boards without Wi-Fi. Checked: product images built for two boards without Wi-Fi (KC868) and
one with Wi-Fi, native tests (735). Nothing tested on hardware.

### Fixed
- Boards without Wi-Fi compile again: the bounded wait for a configuration AP client (R02-01) lives in the Wi-Fi
  code, so the shared network state no longer needs the Wi-Fi roaming library.
- The supervisor compiles again with the crash retry of 0.10.5 (its delay named by its namespace).

### Plan
Stage "shared mobile interface": build fix in 0.10.7; next: both products adopt 0.10.7.

## [0.10.6] - 2026-11-10

### Summary
Web shell and script fixes from the review of 2026-11-10. Checked: page tests (shell 62 → 69), script self-tests
(version-dir guard 35 → 40, release scan 31 → 32, environment rule 26 → 27, flash 31 → 38), native tests (735,
unchanged). Not run in a browser, nothing tested on hardware, no product or board image built.

### Fixed
- Enter (also the phone "Go" key) in the login sheet logs in, once also when pressed again during the request
  (R04-01).
- A sheet replaced by another (e.g. the login opened over a sheet) is no longer closed for its caller by the late
  close event of the old one (R04-02).
- Tab through a locked form no longer opens the login sheet: locked fields take the focus and the reading keys; a
  changing key opens the sheet and cancel gives the focus back to the field (R04-04).
- Confirmation dialogs come one after another; a second request no longer overwrites the open one (R04-14).
- A failing leave check of a section keeps the section and its address (R04-31, shell part).
- A tap on a notice closes it and never reaches the save bar; on the phone the notices sit above a pending save bar
  (R04-39).
- USB flashing has no default board any more and refuses an image of another board than the one on the device
  unless confirmed; it names the env, board and variant before writing (R10-09).
- The version-directory guard tells different uncommitted states apart, and new untracked source files count as a
  change (R10-10).
- The release scan also reads the compressed web page in the image; the source check scans every text type of the
  embedded page (R10-13).

### Plan
Stage "shared mobile interface": review fixes in 0.10.6; next: both products adopt 0.10.6.

## [0.10.5] - 2026-11-10

### Summary
Four fixes from the review of 2026-11-10. Checked: native tests (729 → 735), coverage of changed lines and the script
checks. Nothing was tested on hardware and no product or board image was built.

### Changed
- New contract names: the restart reason `CrashRetry` (supplied by this tree after the product's list, so no product
  adds it) and the field `retry_in_s` of the safe mode status; the retry delay of 30 min is a value of this tree, not
  a product constant.

### Fixed
- Parts switched off by the crash escalation (also Rescue) now retry by themselves after 30 min of stable run; the
  status shows the seconds until the retry (R01-01).
- The portal token is sent only to the configured portal address, never to a registry found by discovery (R02-04).
- The open configuration access point ends at the grace time also while a device is connected to it (R02-06).
- The login lockout can no longer be bypassed by rotating addresses: a locked source is never forgotten and further
  sources share one lockout once all slots are locked (R03-01).

### Plan
Stage "shared mobile interface": review fixes in 0.10.5; next: both products adopt 0.10.5.

## [0.10.4] - 2026-11-10

### Summary
Three fixes from the review of 2026-11-10. Checked: native tests (709 → 729), page tests (shell 59 → 62, page texts
13, push 11, web hooks 19) and the script checks. Nothing was tested on hardware and no product or board image was
built.

### Fixed
- A phone or laptop connected to the configuration access point no longer stops the device from reconnecting to its
  Wi-Fi network forever: the reconnect waits for it at most as long as the access point fallback, then tries once
  and waits again.
- A startupPortal host that answers very slowly or sends an endless reply can no longer stall the registration task
  until the watchdog restarts the device: the whole answer now has one time limit and the task reports alive while
  it waits.
- Logging in from the login sheet after a refused save no longer hangs the page when the product's login uses the
  common request queue; other requests also keep running while the sheet is open.

### Documentation
- Contract 12.3: the login retry of queued requests runs outside the queue and the login hook may use `api()`.

### Plan
Stage "shared mobile interface": review fixes in 0.10.4; next: both products adopt 0.10.4.

## [0.10.3] - 2026-11-07

### Summary
The shared save bar gets the decisions of 2026-11-07. Checked: page tests (shell 54 → 59), style sheet tests, script
checks and screenshots of the fixture save bar at 360 and 1280 px, at rest and with a pending change. No product and
no board image was built.

### Added
- The save bar can hold a help button beside its text and a status line (save result, error, hint) that stays
  visible when nothing is pending; such a bar rests at the end of its section and sticks only while changes wait.

### Changed
- When a change needs a restart the save button reads "Zapisz i uruchom ponownie"; on a phone it takes two thirds
  of the button row.
- A save bar without a cancel action shows no "Anuluj" button.

### Plan
Stage "shared mobile interface": save bar extended in 0.10.3; next: both products adopt 0.10.3.

## [0.10.2] - 2026-11-07

### Summary
Shared fixes from the page audits of both products. Checked: page tests (shell 41 → 54, page texts 13, push 11, web
hooks 19), style sheet tests (11 → 16), preview server tests, the login lockout native test, script checks and
screenshots of the fixture page at 360, 390, 820 and 1280 px in both themes. No product and no board image was built.

### Added
- The login sheet says in one line why a login is needed (a product can name the reason per control).
- The login tells apart an empty password, a wrong password, too many tries (with the time left) and a lost
  connection; the device names the seconds left of a login lockout.
- The shared save bar lists the changed fields, can show a restart note and can save its form with Enter.
- The real header height is available to the products' sticky bars.
- A section can have its own desktop name (e.g. "Zasoby" from 960 px), in the side navigation and the header title,
  which follows the window across 960 px; helper classes show content on one view only.

### Changed
- From 960 px the side navigation calls its second group "Ustawienia i diagnostyka" (a product text); the phone keeps
  "Więcej".
- The header says "Administrator" with a login instead of "Zalogowano".
- The first Tab after the page loads reaches the skip link, the header and the navigation before the content.

### Fixed
- Card titles are body size again (they had become larger than the page title), and file-picker labels look and
  respond like buttons again.
- The save bar wraps on a narrow phone: its text on one row, the buttons below, instead of a tall narrow column.
- No focus frame around a section heading after a section change.
- The memory page's partition table no longer widens a 360-390 px phone page; empty task stacks say so; an empty
  graphics checksum is left out of its line.
- The graphics upload hint no longer names one product's screen; the firmware upload hint no longer points at a
  project folder.
- The preview server leaves a switched-off feature out of the status feature list.

### Documentation
- Contract 12.3, 12.4, 12.5, 12.6 and 12.7 (adopting 0.10.2); design record decisions of the 2026-11-07 audits.

### Plan
Stage "shared mobile interface" closed with 0.10.2 for both products; next: both products adopt 0.10.2.

## [0.10.1] - 2026-11-07

### Summary
Checked: page tests (shell 41, page texts, push, web hooks), style sheet tests, script self-tests and screenshots of
the fixture page from the preview server at 360, 375, 390, 820 and 1280 px in both themes. No product and no board
image was built.

### Fixed
- A change answered "login required" now opens the login sheet and is sent once more after a successful login;
  a cancelled login or a second refusal reports the error, without a loop.
- Text fields of a locked area no longer take focus or keys without a login; the login opens and the field gets
  the focus afterwards.
- On a 360-390 px phone the product's header content moves to a second header row, so the section title stays
  readable.
- The "skip to content" link focuses the content instead of switching to the first section.
- Hidden elements always stay hidden, also over a component's own display rule.
- Documentation files next to the page files are never served or embedded.
- The upload progress bar moves without re-layout; the filter chips row shows a fade at its edge on the phone.

### Added
- A marker for controls inside a locked area that change nothing (help, show/hide, copy): never stopped by the lock.
- Count badges on the navigation entries (tab, side entry, "Więcej" row, a dot on "Więcej").
- Page screenshots read the section list from the page itself, so every product is photographed without a fixed
  tab list.

### Plan
Shared mobile interface: shell and contract done (0.10.0), fixes from both product migrations done (0.10.1);
remaining: products adopt 0.10.1.

## [0.10.0] - 2026-11-07

### Summary
Checked: native tests, script self-tests, page tests (shell, page texts) and the fixture page in a local browser
against the preview server at 360, 390, 820 and 1280 px in both themes (no horizontal scroll, tab targets at least
44 px, sheet and login at 360 px, side navigation at 1280 px). Neither product nor the fixture was built for a board.

### Changed
- Contract change, breaking for both products: the shared style sheet now defines the design tokens and the base
  look of buttons, fields, links, focus, disabled controls, switches and reduced motion; products must stop defining
  them (contract section 12).
- Contract change, breaking for both products: contract section 12 now describes the page shell (head lines, page
  skeleton, section table and hooks, session lock, components, tokens, migration list) and section 4.3 the elements
  the shared scripts need; products must adopt the shell.
- On a narrow phone (below 560 px) the header shows the section title and the login button; the product name and
  the access text stay for screen readers only.
- Focused elements stay clear of the sticky header and the tab bar; headings wrap in balanced lines.
- Dark is the default look of the device page; light stays available, auto picks one of the two.
- Page screenshots are taken at 360, 390, 820 and 1280 px by default.
- Without a stored choice the theme button starts at dark and goes dark, light, auto.
- One session lock for both products: a change control tapped without a login stays enabled, opens the login in a
  bottom sheet and runs once after a successful login; everyday controls are never stopped.

### Added
- Shared design record of the device page (`web/design.md`): intent, tokens per theme, measured contrast, decisions,
  icon licence.
- Page size script (`scripts/build/web_size.py`): gzip size of the embedded page set and, with a firmware image and its
  partition table, the free and projected free bytes of the app partition.
- Shared page shell (`web/js/shell.js`): the product declares its sections in one table; address-hash routing with a
  leave check, header with the access state and one log in / log out button, bottom tab bar with "Więcej" on the
  phone, side navigation from 960 px, bottom sheet, fourteen inline icons from Font Awesome Free.
- Shared components in the style sheet: section card, list row with its own switch area, search field, filter chips,
  form field, save bar, toasts above the tab bar.
- The fixture product's page uses the shell: six sections, an object list with search, chips and switches, an edit
  sheet, a settings form with the save bar, restart confirmation and the login state.

### Documentation
- Contract section 12 rewritten for the page shell; tests check that the shell's functions and the contract's list
  match both ways, and the token table parser reads the new section.
- README names the page shell; design record completed.

### Plan
Shared mobile interface (`docs/mobile-ui.md`): platform done (tokens, shell, components, contract); next
the bridge product adopts it, then the panel product.

## [0.9.31] - 2026-11-06

### Summary
Native tests and script self-tests only; neither product nor the fixture was built for a board.

### Changed
- Contract change: products must supply the startupPortal tile description (`net::portal_description()` in
  `net/product_net.h`, contract section 7.2); until now every product registered with one fixed text.
- SDK package script: environment names `PLAT_SDK_OUT_DIR` and `PLAT_SDK_LOG`, log `/tmp/plat-build-sdk.log`; the old
  names set alone stop the script with a message naming the new one.
- Flash script messages and the shared page texts name the device ("urządzenie") instead of a product.

### Documentation
- Contract names the first product by its new name; script comments name the product's macros of `project_config.py`; shared code comments no longer name a product.
- Shared mobile interface design (op. 2026-11-07): `docs/mobile-ui.md`.

### Plan
Product names out of the shared tree: portal description and scripts done; next both products' adoption of 0.9.31.

## [0.9.30] - 2026-11-06

### Summary
Native tests only; the fixture was not built for a board and nothing ran on a board.

### Added
- Shared login library (password rule, PBKDF2 stored form, sessions, lockout, CSRF and access matrix), with the
  throttle of repeated refusal log lines and the access level of a request by its address (Z-915).
- Shared login routes (access state, first password, login, logout, password change) with session cookies, lockout of
  one source after 5 failed logins for 5 minutes, refusal counters, and helpers for a product's password migration and
  backup restore (Z-915).
- Setup gate in the web server: before the first administrator password no API read is answered, only the access
  state, the first password, health and page files (Z-915).

### Changed
- Contract sections 4 and 4.1: products no longer define the login checks; they supply only the password store and
  extra access-state fields and register the shared login routes. Breaking for products: they must adopt (Z-915).
- The core dump download needs a session but no cross-site header, so a plain download link works once logged in.
- The minimal web mode after repeated crashes keeps the login routes, as firmware upload and restart need a login.
- The page preview server mocks the session login: access state, first password, login with lockout, logout and
  password change, the cross-site check and the setup gate; page photos log in through it (Z-915).

### Removed
- The default that opened every shared diagnostic read; reads now open once an administrator password is set.

### Plan
Shared login: library and web server glue done; next the products' adoption.

## [0.9.29] - 2026-11-06

### Summary
Native tests and script tests only; the fixture was not built for a board and nothing ran on a board.

### Added
- Products can wake the network task after posting work for it through one shared function instead of reaching into
  its internals (K-08).
- A required watchdog stage `services` for the start of plugins and the product's own services in the app loop, so a
  hang there is no longer reported as `setup`; each product adds it at the end of its stage list (K-17).
- The complexity check also measures the scripts of the web page, shared and product, at the same limit (X-12).
- Coverage ratchet: `coverage.sh --ratchet` refuses a drop of any library below the product's stored baseline,
  `--ratchet-update` raises the baseline (X-01).

### Changed
- The operator scripts for firmware upload and crash dumps send the cross-site request headers on every request, also
  with the Basic login, so a product may require them on every change (W-05).

### Plan
Products adopt 0.9.29: stage `Services`, `wake_net_task()`, a coverage baseline file; then move the scripts to sessions.

## [0.9.28] - 2026-11-06

### Summary
Script tests of the page scripts only; nothing built here, not run on a board.

### Added
- The texts of the shared web page scripts (firmware upload, log view, memory page, connection errors, network
  modes, reset reasons, signal words, theme names, number format) can be given in the page language by the product;
  without them the page shows the same Polish texts as before. Error texts sent by the firmware stay Polish (W-19).

### Plan
Products adopt 0.9.28; a product with an English page supplies its texts.

## [0.9.27] - 2026-11-06

### Summary
Script tests only; the checker was run on the existing images of both products, nothing built or run on a board.

### Fixed
- The stack frame check of a built image reads each function's frame from that function's own bytes instead of a
  disassembly, so it no longer reports the frame of a neighbouring function (false 7696 B and 8920 B frames, Z-922)
  and can no longer hide a large one; a function without its own frame is counted, and an unreadable image fails.

### Plan
Both products adopt 0.9.27; build_all keeps calling the same checker.

## [0.9.26] - 2026-11-06

### Summary
Native and script tests only; not built here (the products build it), not run on a board.

### Changed
- Every request to the web server (reads, page files, the status WebSocket, every product route) must name the device
  by one of its own names (address, host name, name.local, AP address, the startupPortal vhost); a page of another
  site whose name was rebound to the device is refused, on the configuration AP redirected to the setup page. The
  health routes stay open for startupPortal.
- The web server's own error replies (unknown route, timeout, too large headers, internal error) carry the
  anti-framing and nosniff headers like every other reply.
- The settings contract no longer lists a whole-settings `get()`; the copy function returns whether it was taken.

### Plan
Both products adopt 0.9.26; a proxy under a name other than the portal vhost no longer reaches the page.

## [0.9.25] - 2026-11-05

### Summary
Native tests only; built by the products, not run on a board.

### Added
- DE fix check of the TF-Bus receiver shared by both products: the start condition (declared fix and the start-up
  read of the DE pin) and the read itself, so a product refuses to listen on a board without the pull-down on DE.

### Plan
Both products adopt 0.9.25; the receiver products add their declaration setting and start refusal.

## [0.9.24] - 2026-11-05

### Summary
Native and script tests only; built by the products, not run on a board.

### Changed
- The release scanner checks only the public files of a release set (`firmware.bin`, `assets.bin`); the local
  `firmware.elf` is scanned only on request (`--elf`).
- The release scanner reads an optional `release_scan_allow.txt` of the product: literals the image must keep (for
  example an old stored name read once for a migration) are not reported.
- The file system is mounted under `/fs` (the files themselves stay where they are), and an image upload no longer
  recognises the marker of images up to 0.3.5; one log line names the CLU instead of the vendor.

### Plan
Both products adopt 0.9.24 and rerun the release scanner.

## [0.9.23] - 2026-11-05

### Summary
Script tests only; built by the products, not run on a board.

### Changed
- Firmware builds map the absolute paths of the project, build workspace and PlatformIO dirs to neutral ones, so
  images no longer carry the build machine's paths (user name) in file names.

### Plan
Both products adopt 0.9.23 and rerun the release scanner.

## [0.9.22] - 2026-11-05

### Summary
Script tests only; not run on a board and no image changes.

### Changed
- Release scanner: the local deny-list has one fixed path outside the repositories, shared by both products; the
  environment override stays.
- Release scanner: a deny-list value may contain "#" (e.g. a password); only a line starting with "#" is a
  comment.

### Plan
Both products adopt 0.9.22 and run the scanner before every public release.

## [0.9.21] - 2026-11-05

### Summary
Script tests only; not run on a board and no image changes.

### Added
- Release scanner: before a release a product scans its images for data of the operator's environment (private
  addresses, home network host names, every value of a local deny-list kept outside the repositories, the values of
  the old local secrets header, the build machine's names); findings print masked.
- Source rule in the target check: no include of the local secrets header, no private address outside the
  configuration access point subnet and no home network host name in the sources and web pages.

### Documentation
- Contract section 1: the source rule and the release scanner; README: how a product runs the scanner.

### Plan
Both products adopt 0.9.21 and run the scanner before every public release.

 - 2026-11-04

### Summary
Native tests, script checks and builds of the fixture and both products; not run on a board.

### Fixed
- The captive-portal check of the web server no longer copies the whole product settings onto the web server's
  stack to read the device name: the network status now carries the name the network applies, and the check reads it
  there. Its stack frame no longer grows with the product's settings (decision 2026-11-04: fix the function, keep the
  settings fields at their size).

### Documentation
- Contract section 5: the hostname in the network status.

### Plan
Both products adopt 0.9.20; the second one gives its TF-Bus controller field back its full length. Later: the rest of
the review's low items, a BSSID pin, a shared critical-work flag for roaming.

## [0.9.19] - 2026-11-03

### Summary
Native tests and script checks only; the receiver code is not compiled for a board yet (fixture and product builds
on order), not on a board.

### Added
- Passive analysis of the RS-485 module bus as a shared library of both products (decision 2026-11-03): line timing,
  frame end by length and check byte, request/reply pairing with the bus and module errors, the module table and the
  error log. It moved here from the first product's sniffer unchanged in its results; the product's capture files and
  page stay the product's. Every result now goes to up to four observers, so a capture and a monitor can share one
  analysis.
- Module monitor on top of it: per module the replies missed over an hour, the controller's retries, the supply
  voltage, the last reply and a bus summary, with three findings (module silent, too many missed replies, supply low)
  whose limits each product supplies; the learned module serials can be kept in a file and loaded back.
- Receive-only bus receiver: holds the transceiver's driver-enable line low before anything else and reads the bus
  without ever transmitting; a new check refuses any write call or transmit pin in its code.

### Fixed
- A reply that is still in the UART driver when the reply window ends is no longer reported as missing.
- The module table drops the type learned for an address when a new module serial takes that address.

### Documentation
- Contract: section 20, the bus receiver (build, pins, start order, sizes, limits, use, the receive-only check).
- Name check (decision 2026-11-03): forbidden are only the trademark of the bus vendor, the consuming products' names
  and the operator's environment (addresses outside the documentation ranges, his domain); technical and industry names
  of the bus, its controller, its modules and the protocols are allowed everywhere. Example addresses of the
  documentation ranges are allowed. A worktree's `.git` file is no longer scanned. The list of remaining names fell from
  567 to 160 lines.

### Plan
Each product adopts 0.9.19: the first product moves its sniffer onto these libraries, the second builds its bus
monitor on them. Later: the rest of the review's low items, a BSSID pin, a shared critical-work flag for roaming,
Polish page texts in the shared scripts, 160 lines of the name ratchet.

## [0.9.18] - 2026-11-02

### Summary
Native tests and fixture checks; not on a board.

### Changed
- Contract: the product supplies the startupPortal discovery name through a hook that may read the settings instead
  of a fixed constant, so a product can let the user set it; a change reported as a portal settings change applies
  at the next discovery round without a restart.

### Documentation
- Contract: the hook, its call point and the settings-change rule (sections 3 and 7.1).
- Contract: CPU clock section states that a product may offer its own clock setting through `cpu_clock::set`; the
  platform itself adds none (section 14).

### Plan
Each product adopts 0.9.18. Later: the rest of the review's low items, a BSSID pin, a shared critical-work flag for
roaming, Polish page texts in the shared scripts, 608 lines of the name ratchet.

## [0.9.17] - 2026-11-02

### Summary
Native tests and a product build (esp32s3-devkit-n16r8); not on a board, no portal found over the air yet.

### Changed
- startupPortal discovery (empty portal address, operator decision 2026-11-02): the device no longer assumes the portal
  runs on the MQTT broker host. It asks the product's fixed portal name first, then sends one mDNS query for the
  portal's service and pings the address and port the answer names; the first portal that answers is used. Nothing
  found: one log line naming both places, the same backoff as before.
- Contract: a product supplies its fixed portal name in the network product header (empty skips that step) and the
  mDNS wait time among its portal tuning values; the settings no longer need the MQTT address field and the product
  state header no longer has the broker switch.

### Removed
- The MQTT broker host as a discovery candidate.

### Documentation
- Contract: discovery order, the mDNS step and its socket use (section 7.1).

### Plan
Each product adopts 0.9.17 and names its fixed portal name. Later: the rest of the review's low items, a BSSID pin, a
shared critical-work flag for roaming, Polish page texts in the shared scripts, 608 lines of the name ratchet.

## [0.9.16] - 2026-11-02

### Summary
Native tests and a product build (esp32s3-devkit-n16r8); not on a board.

### Added
- A product can keep the configuration access point on until its setup is done (operator decision 2026-11-02): with
  the access point mode `fallback` and no admin password set, the access point starts at once and stays on, also
  while the network is connected. It goes off the grace time after both the admin password is set and the network is
  connected, and still not while a client uses it. A product that does not use this keeps the earlier behaviour.

### Changed
- The log line of a started configuration access point says "open" or "password = AP secret" instead of naming the
  admin password, which a product may not use as the access point password.

### Documentation
- Contract: the new product function in the network product header.

### Plan
Each product adopts 0.9.16 (a product without the setup rule passes true). Later: the rest of the review's low items,
a BSSID pin, a shared critical-work flag for roaming, Polish page texts in the shared scripts, 608 lines of the name
ratchet.

## [0.9.15] - 2026-11-02

### Summary
Built in a product (esp32s3-devkit-n16r8, which also compiles the C++ of 0.9.14); native tests; not on a board.

### Fixed
- The SDK checksum check of 0.9.14 stopped every firmware build: it did not read the package list in the form the
  build tool hands it over.

### Documentation
- Contract: the SDK check runs before the scripts that generate or compile, not necessarily first.

### Plan
Each product adopts 0.9.15 (0.9.14 cannot build firmware). Later: a dedicated random access point secret (waits for
the operator), the rest of the review's low items, a BSSID pin, a shared critical-work flag for roaming, Polish page
texts in the shared scripts, 608 lines of the name ratchet.

## [0.9.14] - 2026-11-02

### Summary
Fixes from the code review of 0.9.13. Native tests and script self-tests only; not built, not on a board.

### Added
- The operator scripts (firmware update and core dump download over the network) log in the way the product names in
  its script data: password per request (default) or a login session with its cookie and request headers, logged out
  at the end. A refusal that cuts the connection during the upload now shows the device's answer. A new option agrees
  to installing the other product's firmware.
- Products can close the shared diagnostic reads (log, memory figures, heap list, status push) with their own read
  check; by default they stay open.
- The SDK package is pinned by its checksum in the shared build settings and checked before every build; the SDK
  rebuild checks its base archive the same way.

### Changed
- The variable that gives the scripts the admin password is named by the product.

### Fixed
- The setup page redirect of the configuration access point applies only to requests that came over the access point,
  and the device's `.local` name and its portal name count as its own; a page opened over the home network keeps
  working while the access point is still on.
- A firmware rejected after an update (not healthy in time) now reports the rollback as the restart reason, with the
  last log lines kept.
- A second firmware upload in the second before the restart no longer erases the update just written.
- A refused firmware upload no longer leaves megabytes of unread data for the web server.
- A failed confirmation of new firmware is logged once and retried, and the time limit still applies.
- Two restarts requested at the same moment run the shutdown once.
- The shutdown of a stalled web client can no longer hit another service's connection that took over the same number.
- No memory read past a short access point secret when the admin password changes.
- An upload refused for a missing login goes through the product's login hints on the page.
- The page compressor no longer drops code after a `/*` or a backtick inside a regular expression.
- Redirect and core dump answers carry the frame guard header.
- An empty firmware file and a missing core dump tool give a clear message instead of a script crash.

### Documentation
- Contract: script login data, the read check, the SDK pin, the internal-RAM portal task stack (now a build check).

### Plan
Each product adopts 0.9.14: adds the SDK check to its build scripts and names its login style and password variable
for the scripts. Later: a dedicated random access point secret (waits for the operator), the rest of the review's low
items, a BSSID pin, a shared critical-work flag for roaming, Polish page texts in the shared scripts, 608 lines of the
name ratchet.

## [0.9.13] - 2026-11-02

### Added
- Cross-product switch: the first start after the other product was installed by an update erases that product's
  stored settings and files, logs each erased item as an error, and remembers the running product; an update within
  one product keeps all data. Each product names its own id and the other products' data in a new product header.

### Plan
Each product adds the new product header and the call in its start order, then tests a switch and a same-product
update on a spare board. Later: a BSSID pin in the product's network settings, a shared critical-work flag for
roaming, gap D setup redirect, Polish page texts in the shared scripts, 608 lines of the name ratchet.

## [0.9.12] - 2026-11-02

### Fixed
- No task watchdog error line at every start (the app task was subscribed twice).

### Plan
Each product sets the new constants (reconnect by scan, roaming, scan times) and tests a reconnect and a move on its
board. Later: a BSSID pin in the product's network settings, a shared critical-work flag for roaming, gap D setup
redirect, Polish page texts in the shared scripts, 608 lines of the name ratchet.

## [0.9.11] - 2026-11-02

### Fixed
- 0.9.10 left the product-name baseline above the new counts (lines with the plain word "gate" no longer count), so
  the tree-cleanliness check of 0.9.10 failed; the baseline is lowered to the real counts.

### Plan
Each product sets the new constants (reconnect by scan, roaming, scan times) and tests a reconnect and a move on its
board. Later: a BSSID pin in the product's network settings, a shared critical-work flag for roaming, gap D setup
redirect, Polish page texts in the shared scripts, 608 lines of the name ratchet.

## [0.9.10] - 2026-11-02

### Fixed
- The tree-cleanliness check counted the plain word "gate" as a product name, so a product taking 0.9.9 failed its
  check on this changelog; only the capital module name counts now.

### Plan
Each product sets the new constants (reconnect by scan, roaming, scan times) and tests a reconnect and a move on its
board. Later: a BSSID pin in the product's network settings, a shared critical-work flag for roaming, gap D setup
redirect, Polish page texts in the shared scripts, 608 lines of the name ratchet.

## [0.9.9] - 2026-11-02

### Summary
The CPU load sampler (load of each core and of the busiest tasks) moved from a product into the shared tree, with the
JSON object of the status reply, so both products run one code. Its behaviour is the product's of before: same timer,
same task, same numbers in the fixture. **A product must add five constants to its `app_config.h` (sample period, view
window, task table capacity, the two lock waits), call `cpu_load::init()` once in `setup()` before the web server, and
write its status `cpu` object with `cpu_load::fill_cpu()`; core labels are an optional hook** (contract section 18).
A product that had its own copy removes it. Tested by native tests and script checks; built only in a product.
Nothing here ran on hardware.

### Added
- CPU load sampler: a sample every period while the load was asked for within the view window, a full task walk only
  when the task set changed, work buffers PSRAM first only while sampling, the last window's result readable from
  any task.
- The `cpu` object of a status reply (window, load per core, per core with an optional label, up to 12 busiest tasks
  with core and priority; `busy` when the result was locked), and a hook for the product's core labels.

### Documentation
- Coverage gate: exception edges no longer count as branches (op. 2026-11-02); the firmware has no exceptions.
- Contract section 18: the constants, the calls a product adds, the label hook, the object, threads and memory.

### Plan
Each product sets the new constants (reconnect by scan, roaming, scan times) and tests a reconnect and a move on its
board. Later: a BSSID pin in the product's network settings, a shared critical-work flag for roaming, gap D setup
redirect, Polish page texts in the shared scripts, 608 lines of the name ratchet.

## [0.9.8] - 2026-11-02

### Summary
The Wi-Fi station can now reconnect through its own scan of every channel to the strongest access point of the
network, and roam to a clearly stronger access point of the same network when the signal stays weak. Both are off
unless the product turns them on, and the scan times of the settings page scan became product settings with the old
values as the example. **A product must add ten new constants to its `app_config.h` when taking this tag; the build
fails without them** (contract section 17). With reconnect by scan and roaming off and the old scan times, the device
behaves as before. Tested by native tests and script checks; the shared Wi-Fi files were compile-checked for the
ESP32-S3 with the fixture product, with the new options off and on. The firmware was not built. Nothing here ran on
hardware.

### Added
- Reconnect by scan (option): after a lost or failed connection the device scans every channel and joins the strongest
  access point of its network; the first scan at once, then a growing wait up to the normal retry time.
- Roaming (option, needs reconnect by scan): a signal below a threshold for a hold time starts a background scan, at
  most once per minimum interval, and the device moves when another access point of the network is stronger by a
  margin. Never during a web request, so never during a firmware upload.
- The shortest scan time per channel and the time back on the own channel between two channels are product constants.

### Changed
- The settings page scan runs through ESP-IDF directly with the product's scan times; with the old values it scans as
  before. Its results are read one at a time instead of being copied into one block.

### Documentation
- Contract section 17: the new constants, reconnect by scan, roaming, scan times; why a drop with reason 34 waited a
  full retry period; 802.11k/v not available in the SDK package.

### Plan
Each product sets the new constants (reconnect by scan, roaming, scan times) and tests a reconnect and a move on its
board. Later: a BSSID pin in the product's network settings, a shared critical-work flag for roaming, gap D setup
redirect, Polish page texts in the shared scripts, 608 lines of the name ratchet.

## [0.9.7] - 2026-11-02

### Summary
A product can push its device status to the page over a WebSocket instead of the page asking for it every few seconds;
the page falls back to asking as soon as the socket fails, is refused or closes. The push is off in a product that adds
nothing: it builds as before, and none of the push code is linked. To use it a product adds the header
`web/ws_product.h` (its constants and its run-time switch), defines the status builder hook as its GET /api/status
builder, registers the new route before the page files, counts it in its route total, calls the push step from its
application loop, loads `push.js` on its page and closes the clients when its switch turns off (contract section 16).
Tested by native tests, page script tests and script checks; built only in a product. Nothing here ran on hardware.

### Added
- WebSocket route GET /api/ws: the product's status document pushed to every connected client at the product's
  interval, built once per push and only while a client is connected; a ping for a silent client, a dead or slow client
  dropped; a client cap of the product; a handshake refused with a close code when the push is switched off, when the
  page is not the device's own (Origin missing or foreign) or when every place is taken; each kind of refused or
  dropped client logged once.
- A run-time switch of the product, read at every handshake and before every push, and a shared call that closes every
  client at once.
- Page script `push.js`: opens the socket, applies each pushed document like a polled one and hands back to polling,
  with a doubling wait (5 s up to 60 s) before the next socket.
- A JSON reply that only keeps its text (no request), so the push uses the same builder as GET /api/status.

### Changed
- With the push on, its WebSocket sessions are never closed as idle or overdue, never closed to make room for a new
  session or for the client limit of the file transfer window, and are kept above the plain sessions in the server's
  own least-recently-used purge; the client cap must leave two plain sessions under the client limit and one under the
  window limit (compile-time check).

### Documentation
- Contract section 16: the status push, what a product supplies and the rules of the socket.

### Plan
A product marks a large, rarely changing reply as revalidated and measures a reload. Later: gap D setup redirect,
Polish page texts in the shared scripts, 608 lines of the name ratchet.

## [0.9.6] - 2026-11-02

### Summary
A product can now let the browser keep one of its JSON replies and ask the device only whether it changed: the
device then answers with a short "not modified" instead of the whole reply. Every existing reply, and every product
that does not use it, sends the same headers as before. Tested by native tests and script checks; the firmware was not
built here. Nothing here ran on hardware.

### Added
- A JSON reply may carry an ETag given by the product: it is then marked for revalidation instead of no caching.
- A shared "not modified" reply with the same security headers, and a check of the browser's If-None-Match header
  (lists, weak tags, `*`; a header too long or malformed means the full reply).
- The page's request function takes a cache mode, by default the old "no caching".

### Documentation
- Contract section 15: revalidated JSON replies.

### Plan
A product marks a large, rarely changing reply as revalidated and measures a reload. Later: gap D setup redirect,
Polish page texts in the shared scripts, 608 lines of the name ratchet.

## [0.9.5] - 2026-11-02

### Summary
A product can now let the browser keep the page's style sheets and scripts for a set time, so a reload does not ask for
each of them again. **A product must add the new constant `cfg::kAssetMaxAgeS` to its `app_config.h` when taking this
tag; the build fails without it.** The value 0 keeps today's caching. Tested by native tests and script checks; the
firmware was not built. Nothing here ran on hardware.

### Added
- New tuning constant `cfg::kAssetMaxAgeS`: browser lifetime in seconds of a page file. With a value above 0 a CSS or JS
  file asked for with the current page version gets a long lifetime. Pages themselves, and files asked for with an old
  or no version, are still checked on every load.

### Changed
- The built-in pages refer to their own style sheets and scripts with `?v=<page set hash>`, also with the value 0. The
  hash itself is computed as before, from the sources, so it does not change.

### Documentation
- Contract section 8: the new constant and which references carry the version.

### Plan
Choose the lifetime in each product and measure a reload on its board. Later: gap D setup redirect, Polish page texts in
the shared scripts, 608 lines of the name ratchet.

## [0.9.4] - 2026-11-02

### Summary
A web client that declares a request body and then stops sending it, or sends it slowly, can no longer reach the request
watchdog. Found by reading the code, not reproduced. Tested by native tests and script checks; the firmware was not
built. Nothing here ran on hardware.

### Fixed
- Receiving a request body now feeds the request watchdog for every piece that arrives; a receive timeout does not feed
  it.
- A body that stops arriving is refused before another wait would reach the watchdog: about 5 s after its last data with
  the fixture's values, with the existing replies. A slow body that progresses still runs up to its deadline.
- The count of receive timeouts in a row now restarts when data arrives, as it was described.
- A JSON body refused as too big, in the whole-body and in the streamed reader, has its read side shut when large, so
  the server does not spend its time purging it.

### Documentation
- Contract section 8: the receive timeout must stay below the watchdog limit (checked at compile time), and how a stalled
  body ends.

### Plan
Run the stalled-body refusal on the boards of both products. Later: gap D setup redirect, Polish page texts in the shared
scripts, 608 lines of the name ratchet.

## [0.9.3] - 2026-11-01

### Summary
Products get one CPU clock function. Tested by native tests and script checks; the fixture
built on both packages. Nothing here ran on hardware from this tree.

### Added
- CPU clock function with the values 80, 160, 240 MHz and auto (ESP-IDF dynamic frequency scaling, 80-240 MHz, no light
  sleep). Optional: a product that never calls it keeps its fixed start-up clock. Contract section 14.
  It needs power management in the SDK (package `esp32-3.3.8-h-panel.2`); on an older package the tree still compiles and
  the function refuses, changing nothing and logging a warning.
- The target check refuses a clock change outside that function.

### Changed
- SDK package `esp32-3.3.8-h-panel.2`: the same libraries with power management enabled.

### Plan
Run the function on the boards of both products. Later: gap D setup redirect, Polish
page texts in the shared scripts, 608 lines of the name ratchet.

## [0.9.2] - 2026-11-01

### Summary
A stalled web client can no longer restart the device. Tested by native tests; the fixture compiled and the first
product's image built. Nothing here ran on hardware from this tree.

### Added
- `supervisor::feed_request()`: feeds the live request guards of the running request.

### Changed
- A new maximum of a heap walk or of the free-size read is logged at debug level, so it no longer appears in the normal
  log; both are still measured.

### Fixed
- Every HTTP reply now goes through one bounded send: a client or link that takes no data for `kHttpSendTimeoutS` cuts
  the reply and closes its session, and later sends of that reply fail at once. The request watchdog is fed when a send
  begins and when the socket takes bytes, never during a wait. Before, the unfed blocking sends of one reply added up
  past the 10 s request watchdog, on a slow link too.

### Plan
Hooks agreed and built in both products; run on the boards of both. Later: gap D setup redirect, Polish page texts in the
shared scripts, 608 lines of the name ratchet.

## [0.9.1] - 2026-11-01

### Summary
Items both products asked for after the first tag. Tested by native, script and page tests; the fixture compiled and the
first product's image built. Nothing here ran on hardware from this tree.

### Added
- Page hooks: extra request headers on every request that carries the login, a product's query and refusal on the firmware
  upload.
- `web/platform.css`: the rules of what the shared scripts generate, against tokens the contract lists.
- Optional product data of the scripts: envs without a board, names of the login fields of the preview.
- A version set records the commit of this tree, and a build refuses a set of another commit.

### Changed
- Replies: `X-Content-Type-Options: nosniff` on every shared reply, `X-Frame-Options: DENY` on JSON replies.
- Firmware upload: refusal texts come from the product (`web::kOtaTexts`, now required), with neutral defaults.
- Socket plan: fields `product_udp`, `product_tcp`, `reserve`, new `portal`; the shell and reserve services of the list are
  optional, and a product without them plans an own socket for the portal client.
- Board platform and SDK package lines moved into `[platform_common]`; a product takes no copy.

### Fixed
- Symbol self-test works with no fixture directory or no rules.
- Fixture: extended memory, memory registry and boot steps at start; its health route is counted.

### Documentation
- Contract: hook signatures, page globals and elements, start order (extended memory, registries, free order of settings
  store and file system), socket plan, page style sheet with its tokens and assumptions.
- Project rules: products change this tree only through this tree (op. 2026-11-01).

### Plan
Hooks agreed and built in both products; run on the boards of both. Later: gap D setup redirect, Polish page texts in the
shared scripts, 608 lines of the name ratchet.

## [0.9.0] - 2026-11-01

### Summary
First version of the shared firmware base as its own tree, taken from the product it grew in. Tested so far by its
native tests and an ESP32-S3 compile of the fixture product; the code ran on hardware only inside that product.

### Added
- Core services: log, watchdog supervisor, crash-loop escalation, file system, memory reports, sockets, task start.
- Network: Wi-Fi station and access point, Ethernet (RMII, W5500), addressing, time, startupPortal registration.
- Web: HTTP server, firmware upload, memory and system routes, page embedding and shared page scripts.
- Build tools, SDK package build, flash and coredump tools, web preview.
- Fixture product and `docs/contract.md`: what a product supplies.
- `check_platform_clean.py`: no upward include, no product name, seven board feature fields.

### Plan
Stage 1 of the product swap: publish this tree, then products take it as a submodule.
