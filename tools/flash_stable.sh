#!/usr/bin/env bash
# SPDX-FileCopyrightText: 2026 Akisa
# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
# Find an M5Stack Tab5 on any USB serial port and flash the latest stable
# release of t5sdk onto it.
#
#   "stable" = highest git tag matching vMAJOR.MINOR.PATCH (no -rc/-beta suffix).
#   The tag is checked out into a detached worktree under build-stable/<tag>
#   (gitignored) and built there, so your working tree is never touched.
#
# Board check (per port):
#   1. USB VID:PID 303a:1001 (Espressif USB-Serial/JTAG), or a USB-UART bridge
#   2. esptool reports "ESP32-P4" and "Detected flash size: 16MB"
#   Probing resets the chip into the ROM bootloader and hard-resets it again.
#
# Usage: tools/flash_stable.sh [options]
#   -p, --port PORT    skip detection, use PORT (still verified)
#   -t, --tag TAG      flash TAG instead of the latest stable tag
#   -n, --detect-only  only list matching boards, do not build/flash
#   -m, --monitor      open idf.py monitor after flashing
#   -y, --yes          do not ask for confirmation before flashing
#   -h, --help
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
EXPECT_CHIP="ESP32-P4"
EXPECT_FLASH="16MB"
PROBE_TIMEOUT=25

PORT="" TAG="" DETECT_ONLY=0 MONITOR=0 YES=0

log()  { printf '\033[1;34m[tab5]\033[0m %s\n' "$*" >&2; }
warn() { printf '\033[1;33m[tab5]\033[0m %s\n' "$*" >&2; }
die()  { printf '\033[1;31m[tab5]\033[0m %s\n' "$*" >&2; exit 1; }

usage() { sed -n '2,/^set -euo/p' "$0" | sed '$d; s/^# \{0,1\}//'; exit 0; }

while [[ $# -gt 0 ]]; do
    case "$1" in
        -p|--port) PORT="${2:?}"; shift 2 ;;
        -t|--tag) TAG="${2:?}"; shift 2 ;;
        -n|--detect-only) DETECT_ONLY=1; shift ;;
        -m|--monitor) MONITOR=1; shift ;;
        -y|--yes) YES=1; shift ;;
        -h|--help) usage ;;
        *) die "unknown option: $1 (see --help)" ;;
    esac
done

# --- ESP-IDF environment ------------------------------------------------------
load_idf() {
    if command -v idf.py >/dev/null 2>&1 && command -v esptool.py >/dev/null 2>&1; then
        return
    fi
    local idf="${IDF_PATH:-}"
    if [[ -z "$idf" ]]; then
        for c in "$HOME/Git/localhost/esp-idf" "$HOME/esp/esp-idf"; do
            [[ -f "$c/export.sh" ]] && { idf="$c"; break; }
        done
    fi
    [[ -n "$idf" && -f "$idf/export.sh" ]] || die "ESP-IDF not found: set IDF_PATH or source export.sh first"
    # export.sh insists on a venv for the *current* python version; reuse an
    # existing one for this IDF if the default is missing.
    if [[ -z "${IDF_PYTHON_ENV_PATH:-}" ]]; then
        local ver env
        ver="$(git -C "$idf" describe --tags 2>/dev/null | sed -E 's/^v([0-9]+\.[0-9]+).*/\1/')"
        env="$(ls -d "$HOME"/.espressif/python_env/idf"${ver}"_py*_env 2>/dev/null | sort -V | tail -1 || true)"
        [[ -n "$env" ]] && export IDF_PYTHON_ENV_PATH="$env"
    fi
    log "loading ESP-IDF from $idf"
    # shellcheck disable=SC1091
    . "$idf/export.sh" >/dev/null 2>&1 || die "sourcing $idf/export.sh failed"
}

# --- board detection ----------------------------------------------------------
usb_id() {  # prints "vid:pid" for a tty, empty if not USB
    udevadm info -q property -n "$1" 2>/dev/null |
        awk -F= '/^ID_VENDOR_ID=/{v=$2} /^ID_MODEL_ID=/{p=$2} END{if(v)print v":"p}'
}

candidate_ports() {
    local p id
    for p in /dev/ttyACM* /dev/ttyUSB*; do
        [[ -e "$p" ]] || continue
        id="$(usb_id "$p")"
        case "$id" in
            303a:*|10c4:ea60|1a86:*|0403:6001|0403:6010|0403:6015) echo "$p $id" ;;
            *) [[ -n "$id" ]] && log "skip $p ($id: not an ESP/USB-UART bridge)" ;;
        esac
    done
}

# Returns 0 if the port carries an ESP32-P4 with 16 MB flash.
verify_port() {
    local port="$1" out chip flash
    log "probing $port ..."
    if ! out="$(timeout "$PROBE_TIMEOUT" esptool.py --port "$port" --before default_reset \
                --after hard_reset flash_id 2>&1)"; then
        warn "$port: esptool failed ($(grep -m1 -iE 'error|fatal' <<<"$out" || echo 'timeout'))"
        return 1
    fi
    chip="$(sed -nE 's/^Chip is (.*)$/\1/p' <<<"$out" | head -1)"
    [[ -z "$chip" ]] && chip="$(sed -nE 's/^Chip type: *(.*)$/\1/p' <<<"$out" | head -1)"
    flash="$(sed -nE 's/^Detected flash size: *(.*)$/\1/p' <<<"$out" | head -1)"
    if [[ "$chip" != "$EXPECT_CHIP"* ]]; then
        warn "$port: chip '${chip:-unknown}' is not $EXPECT_CHIP"
        return 1
    fi
    if [[ "$flash" != "$EXPECT_FLASH" ]]; then
        warn "$port: $chip with flash '${flash:-unknown}', expected $EXPECT_FLASH"
        return 1
    fi
    log "$port: OK -> $chip, flash $flash"
    return 0
}

find_board() {
    local matches=() line port
    if [[ -n "$PORT" ]]; then
        verify_port "$PORT" || die "$PORT is not a Tab5 (ESP32-P4 + 16MB flash)"
        echo "$PORT"; return
    fi
    while read -r line; do
        [[ -z "$line" ]] && continue
        port="${line%% *}"
        verify_port "$port" && matches+=("$port")
    done < <(candidate_ports)

    case "${#matches[@]}" in
        0) die "no Tab5 found. Connect it via USB-C (hold BOOT/reset if it does not enumerate)." ;;
        1) echo "${matches[0]}" ;;
        *) die "several Tab5 boards found: ${matches[*]}. Choose one with --port." ;;
    esac
}

# --- stable release -------------------------------------------------------------
latest_stable_tag() {
    git -C "$ROOT" tag --list 'v*' --sort=-v:refname |
        grep -E '^v[0-9]+\.[0-9]+\.[0-9]+$' | head -1 || true
}

# project directory of the diagnostics app: apps/diagnostics since the SDK split,
# the repository root in older tags
app_dir() {
    if [[ -f "$1/apps/diagnostics/CMakeLists.txt" ]]; then echo "$1/apps/diagnostics"; else echo "$1"; fi
}

build_tag() {
    local tag="$1" wt="$ROOT/build-stable/$1"
    if [[ ! -d "$wt" ]]; then
        log "creating worktree for $tag in ${wt#"$ROOT"/}"
        git -C "$ROOT" worktree add --detach "$wt" "$tag" >/dev/null
    fi
    [[ "$(git -C "$wt" rev-parse HEAD)" == "$(git -C "$ROOT" rev-parse "$tag^{commit}")" ]] ||
        die "worktree $wt is not at $tag; remove it with: git worktree remove --force $wt"
    log "building $tag"
    local proj; proj="$(app_dir "$wt")"
    idf.py -C "$proj" -B "$wt/build" build >"$wt/build.log" 2>&1 ||
        { tail -30 "$wt/build.log" >&2; die "build of $tag failed (full log: $wt/build.log)"; }
    echo "$wt"
}

# --- main -----------------------------------------------------------------------
load_idf
BOARD="$(find_board)"
log "Tab5 on $BOARD"
[[ $DETECT_ONLY -eq 1 ]] && { echo "$BOARD"; exit 0; }

if [[ -z "$TAG" ]]; then
    TAG="$(latest_stable_tag)"
    [[ -n "$TAG" ]] || die "no stable tag (vX.Y.Z) in this repo yet. Create one, e.g.: git tag -a v0.1.0 -m 'v0.1.0'"
fi
git -C "$ROOT" rev-parse -q --verify "$TAG^{commit}" >/dev/null || die "tag $TAG does not exist"
log "stable release: $TAG"

WT="$(build_tag "$TAG")"

if [[ $YES -ne 1 ]]; then
    read -r -p "Flash $TAG to $BOARD? [y/N] " ans
    [[ "$ans" =~ ^[Yy]$ ]] || die "aborted"
fi

log "flashing $TAG -> $BOARD"
args=(-C "$(app_dir "$WT")" -B "$WT/build" -p "$BOARD" flash)
[[ $MONITOR -eq 1 ]] && args+=(monitor)
idf.py "${args[@]}"
log "done: $TAG flashed to $BOARD"
