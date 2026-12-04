# espPlatform

Shared base of ESP32 firmware in C++ (Arduino 3.3.8 / ESP-IDF 5.5.4, PlatformIO + pioarduino, C++23): core services,
network, web server, and the build and flash tools. It is no firmware by itself: a product takes this tree as the
`platform/` directory of its repository (a git submodule) and supplies what `docs/contract.md` lists.

## Layout

- `lib/{core,net,web,diag}/`: hardware-free logic with native tests.
  Generic helpers a product may share (since 0.39.0, `docs/contract.md` section 30): `core_text` (UTF-8, blank
  trim, base64), `core_ms_clock`, `core_crc`, `core_file_replace`, `core_seq_copy`, `core_retry_gate`, `net_text`
  (IPv4), `net_connect_queue`, `web/json_buf`; in `src/core/`: `nvs_handle.h`, `uptime.h`, `file_close.h`.
- `lib/notify/notify_policy`, `notify_transport`, `notify_service`, `notify_api`, `notify_https`, `notify_handoff`:
  the pure fault notifier policy, its MQTT transport, its service, its web API (settings JSON, replies, access), the
  optional HTTPS channels szybkisms.pl and Pushover (settings, requests, replies, transport, channel hook) and the
  test request handoff between httpd and the owner task (`docs/contract.md` section 31).
- `src/{core,net,web,diag}/`: firmware code on the SDK; includes the product's headers by name. `src/notify/`: the
  notifier runtime (settings and state files, owner-task pass, health hook), compiled only with the product's
  `notify/notify_product.h`; its HTTPS task, channel store and check route only with `notify/notify_https_product.h`.
- `web/js/`, `web/platform.css`: shared page scripts, page shell `web/js/shell.js` (sections, tab bar, side
  navigation, bottom sheet, session lock), the notifier page `web/js/notify_texts.js` +
  `notify_view.js` + `notify_page.js`, and
  style sheet (tokens, base rules, components); design record
  `web/design.md`; contract section 12. `partitions/`, `sdk/`: partition tables, SDK package configuration.
- `scripts/{build,test,flash,web,release}/`: build, check, coverage, flash, preview tools; product data in the product's
  `scripts/build/project_config.py`.
- `fixture/`: the smallest product, which compiles and links this tree alone. Never flashed.
- `test/native/{core,net,web,diag}/`: native tests, data in `test/native/fixtures/`; `test/scripts/`: self-tests of
  the tools.
- `docs/contract.md`: the contract with a product. `docs/coding-rules/`: git submodule with the coding rule set of the
  maintainer (not in the public copy).
- `docs/public-release.md`: the public copy without history (`scripts/release/make_public.py`).
- `docs/sdk-build.md`: the SDK package (what differs from the stock one, how to rebuild and check it).

## Run

From this directory:

    pio test -e native                                       # native tests
    bash scripts/test/coverage.sh --diff <base>              # changed-line coverage gate (env native_cov)
    bash scripts/test/coverage.sh --ratchet                  # no library below test/coverage_baseline.json
    pio run -e fixture-s3-n16r8                              # fixture compile for ESP32-S3
    pio run -e fixture-s3-n16r8-nohttps                      # the same without the HTTPS notification channels
    python3 scripts/build/check_platform_clean.py            # no product code or name in this tree (names
                                                             # from ESP_PLATFORM_NAMES, --names or
                                                             # ../esp-release-names.txt)
    PLATFORM_FIXTURE=1 python3 scripts/build/check_targets.py   # target checks with the fixture's data
    PLATFORM_FIXTURE=1 python3 scripts/build/web_size.py     # gzip size of the embedded page set
    python3 scripts/build/test_env_literals.py               # one script test (each test_*.py alone)
    python3 scripts/flash/test_flash.py                      # flashing checks, flash_args grammar, esptool lookup
    bash test/scripts/flash_set/run.sh                       # upload.sh of a flash set against a fake esptool
    bash test/scripts/build_tiers/run.sh                     # build_all.sh --tier / --list env selection

Release scanner, from a product: `python3 platform/scripts/build/scan_release.py --denylist <file> --all bin` (deny-list
outside every repository, or in `ESP_RELEASE_DENYLIST`, else `../esp-release-denylist.txt`; `--elf` adds the local
`firmware.elf`; `--public` adds the public release checks, `--allow-word <word>` drops a deny-list value the product
names publicly; no operator environment in
the images, `docs/contract.md` section 1).

`PLATFORM_FIXTURE=1` is needed only while this tree sits inside a product; alone, the tools take the fixture's data.

## Use in a product

Read `docs/contract.md`. `platformio_common.ini` is the only file of this directory a product's `platformio.ini` reads.

## License

PolyForm Noncommercial License 1.0.0 (`LICENSE`): use, change and share for any noncommercial purpose; commercial use
is not licensed. Every copy must keep the `Required Notice:` line of `LICENSE`. Third-party components bundled with
the firmware (the SDK package: ESP-IDF, arduino-esp32, TinyUSB and others) keep their own licences, see
`docs/sdk-build.md`. The page icons in `web/js/shell.js` are from Lucide (ISC licence, notice beside them;
`web/design.md` "Icons").
