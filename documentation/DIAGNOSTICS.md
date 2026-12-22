# t5sdk — diagnostics app (self-test)

`apps/diagnostics` checks every chip and bus of an M5Stack Tab5 when it starts and shows the
result on the screen. Use it to find out whether a unit works, before you blame your own code,
and to attach a clear report to a bug report. It is a separate app, not part of the SDK.

## 1. Flash it

There are no ready-made binaries yet, so you build it once. Set up ESP-IDF and t5sdk as in
[GETTING_STARTED.md](GETTING_STARTED.md) §1–3, then:

```sh
cd t5sdk/apps/diagnostics
idf.py set-target esp32p4                 # once
idf.py -p /dev/ttyACM0 build flash monitor
```

Flashing replaces whatever app was on the Tab5. Flash your own app again afterwards.

## 2. What you see

About **5 seconds** after power-on the status screen appears:

- **Header:** `T5SDK POWER-ON SELF-TEST`.
- **Tiles:** one per group — Core, Board, Display, IMU, Audio, Camera, ESP32-C6, Removable.
  The colour is the worst result inside the group.
- **Footer:** uptime and the totals: `OK` · `WARN` · `FAIL` · `N/F` (not fitted).

Tap a tile to see its items, tap an item to see its details (measured values, IDs, some of
them live) and its test buttons. `< BACK` goes up one level. Turn the Tab5 and the screen
rotates.

Wi-Fi and the network time start in the background after the screen is up; the ESP32-C6 >
Wi-Fi item updates when they are done.

### Results

| Result | Colour | Meaning |
|---|---|---|
| `OK` / PASS | green | The part answered with the right ID and the check passed |
| `WARN` | yellow | Works only partly, or a non-essential check failed (camera, audio, C6, Wi-Fi report problems as WARN). Read the details |
| `FAIL` | red | The part is missing, gives a wrong ID, or the check failed |
| `N/F` (not fitted) | grey | Optional hardware that is not there: microSD, Tab5 Keyboard, battery. **Not an error** |
| SKIP | grey | Not run because something it depends on failed |

Every check has a time limit. A part that hangs ends up as `FAIL` or `WARN`, never as a frozen screen.

A healthy Tab5 without the keyboard shows **20 OK, 0 WARN, 0 FAIL, 1 N/F**.

## 3. What is checked

| Group | Item | Checks |
|---|---|---|
| Core | SoC | ESP32-P4 revision, cores, clock; licence and notices |
| Core | Flash | 16 MB, chip ID, partitions, LittleFS on the `storage` partition (`/data`) |
| Core | PSRAM | 32 MB present, write/read pattern test (4 MB) |
| Core | Storage | Settings (NVS) readable, files (`/data`, LittleFS) mounted. Nothing is ever erased or formatted on its own: see below |
| Board | I2C bus | Bus recovery if stuck, all expected chips answer (expanders, power monitor, RTC, touch, IMU, audio codecs) |
| Board | IO expanders | Both expanders present, pin states, safe state applied |
| Board | Power rails | Battery-side voltage (INA226), state of the 5 V outputs |
| Board | RTC | RX8130CE answers, time valid, backup flag |
| Display | Panel | ST7121 reset, MIPI-DSI link, frame buffers, backlight |
| Display | Touch | Touch controller ID and resolution; tapping the tiles proves it |
| Display | On-screen keys | The on-screen keyboard used for text input |
| IMU | BMI270 | Chip ID, gravity ≈ 1000 mg, autorotate |
| Audio | ES8388 codec, ES7210 mics | Both codecs answer |
| Audio | Record & play | Ready for the sound test (see below) |
| Camera | SC2356 | Sensor answers with its ID (camera released from reset) |
| ESP32-C6 | ESP32-C6 | The Wi-Fi co-processor powers up and talks over SDIO |
| ESP32-C6 | Wi-Fi | Link to the C6, saved network, connection, time from NTP |
| Removable | microSD | Card mounted (FAT), size, free space, bus; buttons `Speed test` (4 MB write/read), `Mount` / `Unmount` (toggle, the label shows what a tap does) and `Format` (FAT32, erases the card) |
| Removable | Keyboard | Tab5 Keyboard accessory on the expansion port (hot-plug) |
| Removable | Battery | Battery present, voltage |

## 4. Tests you run by hand

Some checks need you: open the item and tap its buttons.

| Item | Buttons | What to expect |
|---|---|---|
| Audio > Record & play | `Tone 1 kHz`, `Record 5 s`, `Play`, `Vol -` / `Vol +` | A clear tone from the speaker; your recording played back. The level meters move while recording |
| Camera > SC2356 | `Live view`, `White bal.`, `Warmer` / `Cooler` | A live picture. `White bal.`: point the camera at white paper; the result is saved on the device |
| ESP32-C6 > Wi-Fi | `Connect`, `Forget`, `Auto-connect` | Scan → pick a network → type the password → connected, with IP address and time. `Forget` asks first. `Auto-connect` switches between ON (connect at boot, reconnect after a drop; default) and OFF (only with `Connect`); the row above it shows the state, and it is kept across restarts and `Forget` |
| Removable > microSD | `Speed test`, `Mount` / `Unmount`, `Format` | Speed test writes and reads back 4 MB (about 4.5 / 1.4 MB/s). `Unmount` before pulling the card; an inserted card is mounted automatically within ~5 s (`Mount` mounts at once, and after an `Unmount`). `Format` erases the whole card (new MBR + FAT32; also factory exFAT cards, which cannot be mounted otherwise): only while unmounted, after two confirmations; the item shows the elapsed time while it runs (a 512 GB card takes minutes) and the result afterwards. A card pulled out while the item is open shows "card removed". At boot the card is mounted by the storage mount manager (NVS `storage`/`sd.auto_mount`, default on) |
| Display > Panel | Backlight slider | Tap or drag the bar: brightness follows at once (1 … 100 %), kept across restarts |
| Display > On-screen keys | `Test input`, `Keys -` / `Keys +` | The keyboard opens; `Keys -/+` changes the key size (saved) |
| Board > I2C bus | `Recover bus` | Forces a bus recovery; all chips should answer again |
| Core > Storage | `Erase settings`, `Format /data` (only when needed) | Shown only when the settings cannot be read (full, or written by a newer ESP-IDF) or `/data` cannot be mounted (never formatted, or damaged). The app then asks right after boot: "Settings unreadable. Erase?" (`Keep, run without settings` / `Erase all settings`) and "Format internal storage?" (`Cancel, keep it as it is` / `Format - ERASES ALL FILES`), each with a second "Really …?" question. Cancel, or no answer within 60 s, keeps everything and the app runs on without settings or `/data`; the buttons stay for later |

The Wi-Fi password is stored on the device **in plain text** (NVS flash). `Forget` deletes it
(after "Forget the stored network?" with `Cancel` as the safe answer).
Do not hand on a unit with a password you care about still stored.

## 5. Reporting a problem

At the end of the boot the app prints the whole result table to the USB serial port. With
`idf.py -p /dev/ttyACM0 monitor` running, it looks like this:

```
post: OK         | Core     | SoC              | ESP32-P4 v1.3, 2 cores @ 360 MHz
post: OK         | Board    | I2C bus          | 8/8 expected devices answer (camera in reset)
post: NOT_FITTED | Removable | Keyboard        | no keyboard @0x6D on G0/G1, INT G50=1
...
post: items: OK 19  WARN 0  FAIL 0  NOT_FITTED/SKIPPED 1  => OK
```

For a bug report, copy the log from power-on to the `items:` line, plus a photo of any item
that is not OK, and open an issue at <https://github.com/freestate/t5sdk/issues>.

## 6. Limits

- The touch check shows that the controller answers; whether touch works everywhere on the
  screen is up to you (tap the tiles).
- Headphone output, the USB-A port, RS-485, Grove and the rear M5-Bus header are not tested yet.
  What is verified and what is still open is listed in [HARDWARE.md](HARDWARE.md).
