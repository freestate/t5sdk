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
| `test_rtc`       | `components/board/board_rtc.c`| BCD parse, VLF flag, one-hot weekday, `tm` range checks, set_utc writeout, I2C error paths |
| `test_kbd`       | `components/kbd/kbd.c`        | event decode (string/modifier/presence), queue limits, `kbd_read`/`kbd_flush`, init guards |

## Conventions

- Assertions come from `mini_test.h`: `CHECK(cond)`, `CHECK_EQ(a, b)`,
  `CHECK_STREQ(a, b)`, and end the `main()` with `RUN("suite name")`.
- Keep every test deterministic: use `host_set_now_us()` (from
  `stubs/esp_timer.h`) instead of sleeping, seed the fake devices below.
- A new suite needs a `test_*.c`, an entry in the `Makefile` (`TESTS` and a
  build rule) and an entry in this table. No CMake: the `Makefile` builds with
  the system C compiler.
- If a component gains a new host-testable header include, add the matching
  stub here rather than in the component — components must never see `stubs/`.
