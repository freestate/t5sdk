#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Akisa
# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
"""Drive the t5sdk development console (CONFIG_T5SDK_DEBUG_CONSOLE) over USB-Serial-JTAG.

Opening the port resets the Tab5; the script waits for "POST complete",
sends the commands and saves everything it received. The log is written line by line as
it arrives (flushed), so it can be read while the capture runs; Ctrl-C / SIGTERM ends the
capture early and keeps what was received.

  tools/tab5_console.py [-p PORT] [-o LOG] [-t SECS] CMD ...
    CMD: a console command (items, show 13, act 5 0, bench, cancel, netdrop, restart, tap X Y,
         "sd info", "sd format --confirm" - WIPES the microSD; quote commands with spaces)
         sleep:N   keep reading for N seconds
         wait:TEXT keep reading until TEXT appears in new output (max 60 s)
         waitlong:SECS:TEXT  the same with a longer limit (e.g. waitlong:900:"sd format:")
"""
import argparse, signal, sys, time
import serial

ap = argparse.ArgumentParser()
ap.add_argument("-p", "--port", default="/dev/ttyACM0")
ap.add_argument("-o", "--out", default="-")
ap.add_argument("-t", "--tail", type=float, default=2.0, help="seconds to keep reading after the last command")
ap.add_argument("--no-wait", action="store_true", help="do not wait for 'POST complete' first")
ap.add_argument("cmds", nargs="*")
a = ap.parse_args()

out = sys.stdout if a.out == "-" else open(a.out, "w")
signal.signal(signal.SIGTERM, lambda *_: sys.exit(0))   # SIGTERM -> finally below

s = serial.Serial()
s.port, s.baudrate, s.timeout = a.port, 115200, 0.1
s.dtr = s.rts = False
s.open()
buf = bytearray()
done = 0                                   # bytes of buf already written to out

def clean(raw):
    text = raw.replace(b"\x1b", b"").replace(b"\r", b"").decode(errors="replace")
    return "\n".join(l.split("m", 1)[1] if l.startswith("[0;") else l for l in text.split("\n"))

def flush_lines(final=False):
    """write the complete lines received since the last call (all of it when final)"""
    global done
    end = len(buf) if final else buf.rfind(b"\n", done) + 1
    if end > done:
        out.write(clean(bytes(buf[done:end])))
        out.flush()
        done = end

def read():
    buf.extend(s.read(4096))
    flush_lines()

def pump(secs):
    end = time.time() + secs
    while time.time() < end:
        read()

def wait_for(text, limit=60, since=0):
    """read until text appears in the output received after offset since"""
    end = time.time() + limit
    while text.encode() not in buf[since:] and time.time() < end:
        read()

try:
    if not a.no_wait:
        wait_for("POST complete")
        pump(1)
    for c in a.cmds:
        if c.startswith("sleep:"):
            pump(float(c[6:]))
        elif c.startswith("waitlong:"):
            secs, text = c[9:].split(":", 1)
            wait_for(text, float(secs), len(buf))      # only output from now on
        elif c.startswith("wait:"):
            wait_for(c[5:], since=len(buf))
        else:
            s.write((c + "\n").encode())
            pump(0.5)
    pump(a.tail)
except KeyboardInterrupt:
    pass
finally:
    flush_lines(final=True)
    if out is not sys.stdout:
        out.close()
