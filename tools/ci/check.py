#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Akisa
# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
"""
t5sdk checks that need no hardware (layer 1). Runs locally and in CI.

  tools/ci/check.py            everything
  tools/ci/check.py build      all projects + config variants (needs ESP-IDF exported)
  tools/ci/check.py spdx       SPDX header in every source file
  tools/ci/check.py docs       links and anchors in the Markdown docs
  tools/ci/check.py build --only diagnostics,wifi_ntp_autoinit

Builds go to build-ci/<name>/ with their own sdkconfig, so local builds and sdkconfig
files are left alone. A build fails on: build error, an unknown Kconfig symbol in any
sdkconfig.defaults, a compiler warning in our code, or a changed dependencies.lock.
"""
import argparse
import glob
import os
import re
import subprocess
import sys
import time

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
CI = os.path.join(ROOT, "tools", "ci")
OUT = os.path.join(ROOT, "build-ci")

# name, project dir, extra sdkconfig defaults (tools/ci/*.defaults), expected failure (regex) or None
BUILDS = [
    ("diagnostics", "apps/diagnostics", [], None),
    ("hello_lvgl", "examples/hello_lvgl", [], None),
    ("wifi_ntp", "examples/wifi_ntp", [], None),
    ("camera_view", "examples/camera_view", [], None),
    ("audio_loop", "examples/audio_loop", [], None),
    ("sd_files", "examples/sd_files", [], None),
    # code paths nobody builds by default
    ("diagnostics_native_backends", "apps/diagnostics", ["native_backends.defaults"], None),
    ("hello_lvgl_rot180_off", "examples/hello_lvgl", ["rot180_off.defaults"], None),
    # hardware trap #2 guard: net must refuse esp_hosted's start before app_main
    ("wifi_ntp_autoinit", "examples/wifi_ntp", ["hosted_autoinit_on.defaults"],
     r'#error "t5sdk net: set CONFIG_ESP_HOSTED_AUTO_CALL_INIT_BEFORE_APP_MAIN=n'),
]

# our sources: warnings here fail the build (managed components and ESP-IDF are not ours)
WARN_RE = re.compile(r"^(/[^:\s]+):\d+:\d+: warning: (.*)$", re.M)
UNKNOWN_KCONFIG_RE = re.compile(r"warning: unknown kconfig symbol '([^']+)'.*? in (\S+)")


def ours(path):
    p = os.path.abspath(path)
    return p.startswith(ROOT + os.sep) and "managed_components" not in p and "/build" not in p[len(ROOT):]


def lock_state(project):
    lock = os.path.join(ROOT, project, "dependencies.lock")
    return open(lock).read() if os.path.exists(lock) else None


def run_build(name, project, extras, expect_fail):
    bdir = os.path.join(OUT, name)
    os.makedirs(bdir, exist_ok=True)
    sdkconfig = os.path.join(bdir, "sdkconfig")
    if os.path.exists(sdkconfig):
        os.remove(sdkconfig)                     # always start from the defaults
    defaults = [os.path.join(ROOT, project, "sdkconfig.defaults")] + [os.path.join(CI, e) for e in extras]
    cmd = ["idf.py", "-C", os.path.join(ROOT, project), "-B", bdir, f"-DSDKCONFIG={sdkconfig}",
           "-DSDKCONFIG_DEFAULTS=" + ";".join(defaults), "build"]
    lock_before = lock_state(project)
    t0 = time.time()
    p = subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
    log = p.stdout
    open(os.path.join(bdir, "ci.log"), "w").write(log)
    problems = []
    if expect_fail:
        if p.returncode == 0:
            problems.append("build succeeded but must fail")
        elif not re.search(expect_fail, log):
            problems.append("failed, but not with the expected error")
    elif p.returncode != 0:
        err = [l for l in log.splitlines() if "error:" in l or "Error" in l][:5]
        problems.append("build failed: " + (" | ".join(err) or "see " + os.path.relpath(bdir, ROOT) + "/ci.log"))
    for sym, src in sorted(set(UNKNOWN_KCONFIG_RE.findall(log))):
        if os.path.abspath(src).startswith(ROOT):
            problems.append(f"unknown Kconfig symbol {sym} in {os.path.relpath(src, ROOT)}")
    for path, msg in sorted(set(WARN_RE.findall(log))):
        if ours(path):
            problems.append(f"warning: {os.path.relpath(path, ROOT)}: {msg}")
    if lock_state(project) != lock_before:
        problems.append(f"{project}/dependencies.lock changed (commit the new lock or pin the versions)")
    return problems, time.time() - t0


def check_build(only):
    if not os.environ.get("IDF_PATH"):
        return ["IDF_PATH not set: export ESP-IDF first (. $IDF_PATH/export.sh)"]
    failures = []
    for name, project, extras, expect_fail in BUILDS:
        if only and name not in only:
            continue
        print(f"  build {name:<30}", end="", flush=True)
        problems, secs = run_build(name, project, extras, expect_fail)
        print(f"{'OK' if not problems else 'FAIL'}  ({secs:.0f} s)")
        failures += [f"{name}: {p}" for p in problems]
    return failures


SPDX_EXT = (".c", ".h", ".cpp", ".py", ".sh")


def tracked_files():
    out = subprocess.run(["git", "-C", ROOT, "ls-files"], stdout=subprocess.PIPE, text=True, check=True).stdout
    return [f for f in out.splitlines() if "managed_components/" not in f]


def check_spdx():
    failures = []
    for f in tracked_files():
        if f.endswith(SPDX_EXT):
            with open(os.path.join(ROOT, f), errors="replace") as fh:
                head = "".join(fh.readline() for _ in range(15))
            if "SPDX-License-Identifier:" not in head:
                failures.append(f"no SPDX-License-Identifier: {f}")
    return failures


def slug(heading):
    h = re.sub(r"[^\w\- ]", "", heading.strip().lower())
    return h.replace(" ", "-")


def check_docs():
    files = [f for f in tracked_files() if f.endswith(".md")]
    files += [os.path.relpath(f, ROOT) for f in glob.glob(os.path.join(ROOT, "documentation", "**", "*.md"),
                                                          recursive=True)]
    files = sorted(set(files))
    anchors = {}
    for f in files:
        in_code = False
        for line in open(os.path.join(ROOT, f)):
            if line.startswith("```"):
                in_code = not in_code
            elif not in_code and line.startswith("#"):
                anchors.setdefault(os.path.normpath(f), set()).add(slug(line.lstrip("#")))
    failures = []
    for f in files:
        text = re.sub(r"```.*?```", "", open(os.path.join(ROOT, f)).read(), flags=re.S)
        for m in re.finditer(r"\]\(([^)\s]+)\)", text):
            target = m.group(1)
            if re.match(r"[a-z]+:", target):         # http:, https:, mailto:
                continue
            path, _, anchor = target.partition("#")
            dest = os.path.normpath(os.path.join(os.path.dirname(f), path)) if path else os.path.normpath(f)
            if not os.path.exists(os.path.join(ROOT, dest)):
                failures.append(f"{f}: missing link target {target}")
            elif anchor and dest.endswith(".md") and anchor not in anchors.get(dest, set()):
                failures.append(f"{f}: missing anchor {target}")
    return failures


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("what", nargs="?", default="all", choices=["all", "build", "spdx", "docs"])
    ap.add_argument("--only", help="comma-separated build names (see BUILDS)")
    a = ap.parse_args()
    only = set(a.only.split(",")) if a.only else None
    failures = []
    for part, fn in (("spdx", check_spdx), ("docs", check_docs), ("build", lambda: check_build(only))):
        if a.what in ("all", part):
            print(f"{part}:")
            f = fn()
            print(f"  {'OK' if not f else str(len(f)) + ' problem(s)'}")
            failures += f
    if failures:
        print("\nFAILED:")
        for f in failures:
            print("  - " + f)
        return 1
    print("\nall checks passed")
    return 0


if __name__ == "__main__":
    sys.exit(main())
