# Host unit tests (CI Layer 2)

Unit tests for the pure-logic parts of the driver layer, compiled for the
host with plain C — no ESP-IDF, no hardware, no network. GitHub CI runs them
on every push to `master` and every pull request; locally:

```
make -C tests/host         # build + run all suites
```

Each test binary compiles the **real** component source file directly
(`#include`-based unit testing) against tiny functional stubs in `stubs/`:
I2C, GPIO, FreeRTOS queues and the esp_timer clock are faked, so the tested
code paths are the same lines that run on-device.

## Suites

| suite            | target                        | what it covers                                                        |
|------------------|-------------------------------|-----------------------------------------------------------------------|
| `test_rtc`       | `components/board/board_rtc.c`| BCD parse, VLF flag, one-hot weekday, factory format, `set_utc` field range checks (nothing written), CTRL1 read failure aborts, `board_rtc_init` INIEN\|CHGEN read-modify-write |
| `test_kbd`       | `components/kbd/kbd.c`        | event decode (string/modifier/presence), queue limits, `kbd_read`/`kbd_flush`, init guards, presence back-off (no reset of a caller's bus), INT probe rate limit |
| `test_net`       | `components/net/net_wifi.c`   | `net_init` bring-up: no-power error leaves nothing behind, retries create the netif/event group/mutex once and do not repeat `esp_wifi_init`, service restart after LINK_FAIL (each scenario forked, fresh statics) |
| `test_display`   | `components/display/display.c`| `display_init` twice is a no-op, `display_flip`/`display_blit` refuse before init, every init failure (incl. after the vsync semaphore) releases all it built |
| `test_tab5`      | `components/tab5/tab5.c`      | `tab5_init` runs once: a second call (also after a failure, also with another config) calls no stage init and returns the first result |
| `test_power`     | `components/board/board_power.c` + `pi4ioe5v6408.c` | safe boot state, `board_rtc_init` on every init (non-fatal), rail owners (shared, idempotent, full table), `board_iox_output_write` refusing owned pins, power-off pulse, second `board_power_init` (F3-4, characterised) |
| `test_storage_nvs` | `components/storage/storage_nvs.c` | T-11: init never erases (`NO_FREE_PAGES`, `NEW_VERSION_FOUND` → `NEEDS_ERASE`), `storage_nvs_erase` refuses without `STORAGE_CONFIRM_ERASE`, erase + re-init with it |
| `test_storage_flash` | `components/storage/storage_flash.c` | T-12: mount with `format_if_mount_failed = false`, failed mount → `BLANK` (superblocks 0xFF) / `CORRUPT` / `FAULT` without a format, `storage_flash_format` refuses without `STORAGE_CONFIRM_FORMAT` and while mounted |
| `test_sd_manage` | `components/sd_manage/sd_manage.c` | T-19 regression lock: `sdm_format` refuses without `SDM_CONFIRM_WIPE` before touching the card; with it: FAT32 + re-mount, failed mkfs gives the card back without a re-mount |

## Conventions

- Assertions come from `mini_test.h`: `TEST_TRUE(x)`, `TEST_FALSE(x)`,
  `TEST_EQ(a, b)`, `TEST_NE(a, b)`; start `main()` with `SUITE("name")` and end
  it with `TALLY("name")` (prints the counts, returns non-zero on a failure).
- Keep every test deterministic: use `host_set_now_us()` (from
  `stubs/esp_timer.h`) instead of sleeping, seed the fake devices below.
- A new suite needs a `test_*.c`, its name in `TESTS` in the `Makefile` and an
  entry in this table. One pattern rule builds every suite; the compiler records
  each file a suite reads (`-MMD`), so editing a component source or a stub
  rebuilds exactly the suites that include it. No CMake: the `Makefile` builds
  with the system C compiler.
- Stubs for SDK headers forward to the real header (`stubs/board.h`,
  `stubs/kbd.h`) so the tests always see the current API; only ESP-IDF and
  FreeRTOS headers are replaced by host versions.
- If a component gains a new host-testable header include, add the matching
  stub here rather than in the component — components must never see `stubs/`.
