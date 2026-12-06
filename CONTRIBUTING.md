# Contributing

Thank you for helping. t5sdk is source-available under the PolyForm Noncommercial
License 1.0.0, and the author also licenses it commercially. To keep that possible,
every contribution needs this agreement.

## Contributor licence agreement

By submitting a contribution (pull request, patch, issue attachment) you confirm that:

1. You wrote the contribution yourself, or you have the right to submit it, and it does
   not contain code under a licence that conflicts with this project (copyleft code such
   as GPL/AGPL cannot be accepted).
2. You grant the copyright holder of t5sdk (Akisa, https://github.com/freestate) a
   perpetual, worldwide, non-exclusive, royalty-free, irrevocable licence to use, modify,
   sublicense and distribute your contribution under any licence, including commercial
   licences and the PolyForm Noncommercial License 1.0.0.
3. You keep the copyright of your contribution and may use it elsewhere.

Write "I agree to the CLA in CONTRIBUTING.md" in your first pull request.

## Practical notes

- Add the SPDX header to new source files:
  `SPDX-FileCopyrightText: 2026 <your name>` and
  `SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0`.
- Code copied from elsewhere keeps its own SPDX header; add it to `THIRD_PARTY_NOTICES.md`.
- Hardware claims: say whether they were verified on a real Tab5.

## Checks before a pull request

`tools/ci/check.py` runs every check that needs no hardware (ESP-IDF 5.5 exported):

```sh
. $IDF_PATH/export.sh
tools/ci/check.py            # everything (builds take a few minutes)
tools/ci/check.py spdx       # SPDX header in every source file
tools/ci/check.py docs       # links and anchors in the Markdown docs
tools/ci/check.py build --only diagnostics,hello_lvgl
```

The build check builds all apps and examples plus config variants (native audio/camera
backends, `DISPLAY_LANDSCAPE_ROT180=n`) in `build-ci/`, each from its `sdkconfig.defaults`. It
fails on a build error, an **unknown Kconfig symbol** (a renamed option is otherwise silently
ignored), a compiler warning in our code, or a changed `dependencies.lock`. It also checks that
`net` refuses to build with esp_hosted's auto-start on ([hardware trap #2](documentation/HARDWARE_TRAPS.md#2-the-c6-must-not-be-started-before-it-has-power-)).

The host unit tests run with the system C compiler, no ESP-IDF needed:

```sh
make -C tests/host
```

GitHub CI (`.github/workflows/ci.yml`, on pushes to `master` and on pull requests) runs
`check.py`, the host unit tests and a Python syntax check of all `*.py` files. Each run keeps
the diagnostics firmware as the artifact `diagnostics-<commit>` for 30 days. To flash it,
unzip it and run, in that folder:

```sh
esptool.py --chip esp32p4 -p /dev/ttyACM0 -b 460800 write_flash @flash_args
```

Hardware checks (on a Tab5) are separate: flash `apps/diagnostics` and expect the self-test
result `OK 19 WARN 0 FAIL 0` (20 with the Tab5 Keyboard plugged in).

