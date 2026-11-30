# SDK package: what it is and how to rebuild it

The firmware of every product of this tree links a prebuilt Arduino SDK libraries package
(`framework-arduinoespressif32-libs`) built from Espressif's sources with a few configuration changes. This page says
what differs from the stock package, how to rebuild it bit for bit from this tree, and how to check what you link.

## 1. What the package is

- Name: `esp32-3.3.8-h-panel.<n>` (current: `esp32-3.3.8-h-panel.6`, `package.json` version `5.5.4+panel.6`).
- Published as release assets of a public repository: the URL in `platform_packages` of `[platform_common]` in
  `platformio_common.ini` (tag `sdk-esp32-3.3.8-h-panel.<n>`); tags are immutable, a change gets the next number. The
  README of that repository lists the provenance.
- Base: Espressif's Arduino 3.3.8 libraries package `esp32-core-3.3.8-libs.tar.xz` (ESP-IDF 5.5.4), URL and sha256 in
  the `; sdk-base:` and `; sdk-base-sha256:` lines of `[platform_common]` in `platformio_common.ini`.
- Built with Espressif's `esp32-arduino-lib-builder` at the pins of the base package's `versions.txt`:

  | Source | Commit |
  |---|---|
  | esp32-arduino-lib-builder (master) | `14a0af9` |
  | ESP-IDF | `735507283d` (v5.5.4) |
  | arduino-esp32 (branch `idf-v5.5.4`) | `c6428be92` |
  | TinyUSB | `eae25b531` |

- Only the chips and memory variants the products use are rebuilt and kept: `esp32` `qio_qspi` and `esp32s3`
  `qio_opi`; every other chip and memory variant is removed from the package.
- ESP-IDF is patched before the build (section 2a, since panel.5); the built libraries report the ESP-IDF version
  `v5.5.4-dirty`.

## 2. Why it differs from the stock package

Espressif publishes no high-performance (`-h`) package after `esp32-3.2.0-h`, and the stock package caps lwIP at 16
sockets. The overrides are appended to the builder's `configs/defconfig.<chip>` / `configs/defconfig.opi_ram`; every
other option keeps the base value. The override files are the one source; each line carries its reason there:

- `sdk/panel-sdkconfig.esp32` (esp32 builds)
- `sdk/panel-sdkconfig.esp32s3` (esp32s3 builds)
- `sdk/panel-sdkconfig.opi_ram` (octal PSRAM builds, the kept esp32s3 variant)

Changes per release (from `CHANGELOG.md` and the comments of `[platform_common]`):

| Release | Chips | Options |
|---|---|---|
| panel.1 | esp32, esp32s3 | `CONFIG_LWIP_MAX_SOCKETS=48`, `CONFIG_LWIP_MAX_ACTIVE_TCP=48` (base: 16) |
| panel.1 | esp32s3 | high-performance setup of `esp32-3.2.0-h` (list A below) |
| panel.1 | octal PSRAM | `CONFIG_SPIRAM_XIP_FROM_PSRAM=y` (code and read-only data from PSRAM) |
| panel.2 | esp32, esp32s3 | `CONFIG_PM_ENABLE=y` (no tickless idle, no light sleep) |
| panel.3 | esp32, esp32s3 | `CONFIG_LWIP_IP_FORWARD=n` (no routing between interfaces, NAT goes with it) |
| panel.4 | esp32s3 | PSRAM, diagnostics and TCP buffers (list B below) |
| panel.5 | esp32, esp32s3 | no option change (sdkconfig equal to panel.4); ESP-IDF heap task tracking patches (section 2a) |
| panel.6 | esp32s3 | `CONFIG_HEAP_TASK_TRACKING=y` removed, base value (off) again (section 2a) |

- A (panel.1, esp32s3): `CONFIG_COMPILER_OPTIMIZATION_PERF=y` (-O2), `CONFIG_ESP32S3_INSTRUCTION_CACHE_16KB=y`,
  `CONFIG_ESP32S3_DATA_CACHE_32KB=y`, `CONFIG_LCD_RGB_RESTART_IN_VSYNC=n`.
- B (panel.4, esp32s3): `CONFIG_PM_PROFILING=y`, `CONFIG_MBEDTLS_EXTERNAL_MEM_ALLOC=y`,
  `CONFIG_SPIRAM_ALLOW_BSS_SEG_EXTERNAL_MEMORY=y`, `CONFIG_HEAP_TASK_TRACKING=y`, `CONFIG_LWIP_TCP_WND_DEFAULT=11520`,
  `CONFIG_LWIP_TCP_SND_BUF_DEFAULT=11488`. `CONFIG_HEAP_TASK_TRACKING=y` was dropped again in panel.6.

The release assignment of panel.1 and panel.2 follows the comments in `scripts/build/build_sdk.sh`
(`kDerivedKeys`); the override files hold the state of the current release only. Options the SDK derives from these
(the other members of the same choices, cache sizes) are listed in `kDerivedKeys` of the script.

The script also adds two `-Wno-error` options to the builder's `CMakeLists.txt`: -O2 turns two warnings in code the
firmware does not link (Matter) into errors; the high-performance builder had the same options.

## 2a. ESP-IDF patches (panel.5) and heap task tracking off (panel.6)

With panel.4 (`CONFIG_HEAP_TASK_TRACKING=y`) every image hung at boot: the tracking lock was a mutex, and ESP-IDF's
own task watchdog reconfiguration frees memory inside a critical section (interrupt watchdog, rollback; seen on a
KC868-A2v3). panel.5 is panel.4 plus three heap task tracking fixes of ESP-IDF `release/v5.5`, kept in this tree as
`git format-patch` files in `scripts/build/sdk_patches/esp-idf-v5.5.4/`:

| File | Upstream commit | What |
|---|---|---|
| `0001-ci-heap-add-task-tracking-realloc-handle-reuse-test.patch` | `a3c4103f` | test only; needed for 0004 to apply |
| `0002-fix-heap_task_info-Fix-incorrect-current_usage-subtr.patch` | `ce82719e` | usage count on reallocation |
| `0003-fix-heap-reset-alloc_stat-before-realloc-lookup.patch` | `b475fda9` | usage count on reallocation |
| `0004-fix-heap-use-critical-section-for-task-tracking-lock.patch` | `0ffb79d3` | tracking lock becomes a critical section |

`build_sdk.sh` (`kIdfPatchDir`) mounts the directory read-only into the container and applies every `*.patch` in name
order to the ESP-IDF checkout at the pinned commit, each checked first with `git apply --check`. A patch that does not
apply stops the build (exit 1, `FAIL ESP-IDF patch <name>` in the log, no package). Because the tree is modified, the
built libraries report `v5.5.4-dirty` as ESP-IDF version.

Since panel.6 heap task tracking is off (`CONFIG_HEAP_TASK_TRACKING` at its base value). The patches did not remove
the deadlock: on panel.5 an esp32s3 image hung with the interrupt watchdog at about 8% of starts and once during work.
Its core dump shows core 1 in `esp_lcd_new_i80_bus` -> `heap_caps_calloc` -> `heap_caps_aligned_alloc_base` ->
`heap_caps_update_per_task_info_alloc` -> `create_new_task_stats_entry` -> `create_new_heap_stats_entry` ->
`multi_heap_malloc` -> `multi_heap_internal_lock`: inside the tracking lock (a critical section, interrupts off) it
spins forever on the PSRAM heap lock (`InterruptWDTTimoutCPU1`). Other hangs of the same image left the panic handler
itself stuck (saved PC in `_DoubleExceptionVector`, `panicHandler` / `panic_enable_cache`). The patches stay in the
build: they are upstream fixes and compile to nothing with tracking off, so they no longer matter.

Licence: the patches are ESP-IDF upstream code (Espressif and contributors, authors in each patch header) under the
Apache License 2.0 of ESP-IDF; they are not covered by this tree's `LICENSE`.

## 3. Prerequisites

- Linux x86-64 with `bash`, `docker` (the build runs in a container), `git`, `curl`, `tar`, `xz`, `zip`,
  `sha256sum`, `flock`, `python3`.
- Network access to GitHub (builder, ESP-IDF, arduino-esp32, TinyUSB, base package, managed components) and to the
  Docker registry (base image `ubuntu:24.04`, pinned by digest in the script as `kBaseImage`).
- About 20 GB of free disk in `~/pio-build/sdk` (the work dir of the last build measured 17 GB: builder clone,
  ESP-IDF with submodules, tools, container work, earlier packages).
  `~/.platformio` is never touched.
- A full build of both chips takes on the order of an hour or more on a desktop machine (not measured here).

## 4. Rebuilding

From the project root (the directory with `platformio.ini`; in a product that is the product root, the tree sits in
`platform/`; this tree alone is its own project root):

```sh
# product
platform/scripts/build/build_sdk.sh
# this tree alone
scripts/build/build_sdk.sh
```

What it does, in order (details in the script header):

1. Checks the tools and that the product's envs use the memory variants the package keeps
   (`SDK_VARIANT_SOURCES` of the product's `scripts/build/project_config.py`; this tree alone: the fixture's).
2. Downloads the base package from the `; sdk-base:` URL and checks it against `; sdk-base-sha256:`.
3. Clones the builder into `~/pio-build/sdk/lib-builder`, checks out the pins, appends the override files to its
   tracked `configs/defconfig.*` (restored from git at exit).
4. Builds the container image from the builder's own `tools/docker/Dockerfile` with the pinned base image, then runs
   `./build.sh -s -t <chip>` for `esp32` and `esp32s3` with ESP-IDF, arduino-esp32 and TinyUSB at the pins; the base
   `dependencies.lock` of each chip is copied in first so managed components keep the base versions.
5. Fatal checks (exit 1, no package): every result file present, the built `versions.txt` names the pinned commits,
   every override present in the built `sdkconfig` and in `sdkconfig.h` of the kept memory variant.
6. Replaces `esp32/` and `esp32s3/` of the base package, prunes it, sets the `package.json` version, zips it.
7. Writes a comparison report against the base (`<package>.compare.txt`): differences beyond the overrides are
   reported, never hidden (exit 1 when there are any).

Output in `$PLAT_SDK_OUT_DIR` (default `~/pio-build/sdk`): `esp32-3.3.8-h-panel.<n>.zip`, `.zip.sha256`,
`.compare.txt`. Full log: `/tmp/plat-build-sdk.log`; `build_sdk.sh --parse <log>` re-prints its summary. Exit codes:
0 package equal to the base apart from the overrides, 1 differences or a failure, 2 usage, tools, lock or base URL.

A new release changes `kPackageName` and `kPackageVersion` in the script and the override files or patches, and gets the next
`panel.<n>`.

## 5. Checking the sha256

`[platform_common]` pins the package: `platform_packages` names the release URL, `custom_sdk_sha256` its sha256.
Every firmware env runs `pre:platform/scripts/build/verify_sdk.py` before anything is compiled: it downloads the
archive of the URL once, compares its sha256 with the pin and stops the build on a mismatch (a marker beside the
installed package skips the download on later builds; a changed URL or sum checks again). By hand:

```sh
sha256sum esp32-3.3.8-h-panel.6.zip      # equal to custom_sdk_sha256 of platformio_common.ini
```

A rebuilt package is not expected to give the same sum as the published one (archive timestamps, build paths);
compare the `.compare.txt` report and the `sdkconfig` files instead.

## 6. Using a self-built package

Point the env at your archive and pin its sum, in a `platformio_local.ini` (gitignored) or the env itself:

```ini
[platform_common]
platform_packages =
	platformio/framework-arduinoespressif32-libs@file:///path/to/esp32-3.3.8-h-panel.6.zip
custom_sdk_sha256 = <sha256 of that zip>
```

`verify_sdk.py` reads the env's `custom_sdk_sha256` first, then the one of `[platform_common]`. An env without a
`framework-arduinoespressif32-libs` entry (stock SDK) is not checked. Whether `verify_sdk.py` downloads a `file://`
URL is not checked here.

## 7. Licences of the bundled components

The package contains libraries built from Espressif's and third-party sources; the licence files below were read in
the builder clone at the pinned commits:

| Component | Licence | File read |
|---|---|---|
| ESP-IDF (`735507283d`) and its patches (section 2a) | Apache License 2.0 | `esp-idf/LICENSE` |
| arduino-esp32 (`c6428be92`) | GNU LGPL 2.1 | `components/arduino/LICENSE.md` |
| TinyUSB (`eae25b531`) | MIT | `components/arduino_tinyusb/tinyusb/LICENSE` |

Not checked: the licence of esp32-arduino-lib-builder itself (no licence file at its root at `14a0af9`), the
components fetched by the ESP-IDF component manager (`managed_components/`, each with its own licence), the ESP-IDF
submodules and binary blobs (Wi-Fi, Bluetooth, PHY libraries under their own terms), and the licence notes of the
base package. The licence of this tree (`LICENSE`) does not cover the package or its components.
