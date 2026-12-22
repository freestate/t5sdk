# storage — microSD (FAT), internal flash (LittleFS), NVS

| Function | Notes |
|---|---|
| `storage_sd_mount(path)` | Powers the card (LDO_VO4), mounts its FAT volume at `path` (NULL = `/sdcard`). **Never formats a card.** `ESP_ERR_TIMEOUT` no card, `ESP_FAIL` no FAT volume |
| `storage_sd_unmount()` | Unmount + power down. Call before the card is removed |
| `storage_sd_info(&i)` | Name, capacity, FAT size / free, bus width and clock |
| `storage_sd_check()` | Asks the card (CMD13). Gone → unmounts, `ESP_ERR_NOT_FOUND`. The Tab5 has **no card-detect pin**: call it periodically (the diagnostics app does it twice a second while the item is shown) |
| `storage_sd_ensure()` | **Mount manager, the call for apps.** Mounted → CMD13 check (removed card → unmount, `GONE`); not mounted → try to mount (`READY` / `CHANGED`). Idempotent; call it every 1–2 s or before opening files. Without a card it waits for the card-init timeout: call it from your own task, not from the UI loop |
| `storage_sd_state()`, `storage_sd_state_str()` | `UNMOUNTED` (not tried, or unmounted on purpose) · `NOT_PRESENT` · `READY` · `FAULT` (card answers, no usable FAT volume) |
| `storage_sd_on_event(cb, arg)` | Up to 4 subscribers: `STORAGE_SD_EV_READY`, `EV_CHANGED` (a different card than before, by CID), `EV_GONE`. Runs in the task that called ensure/check/mount/unmount, outside the storage lock |
| `storage_sd_config_get/set()`, `storage_sd_config_apply()` | Runtime settings in NVS (namespace `storage`): `sd.auto_mount` (default on), `sd.freq_khz` (default `CONFIG_STORAGE_SD_FREQ_KHZ`). Used at the next mount; `ensure()` loads them once by itself |
| `storage_sd_raw_begin(&card)`, `storage_sd_raw_end(remount)` | Raw card access for maintenance tools (`sd_manage` format), not for apps: brings the card up without mounting it (also a factory exFAT card), refuses while mounted, blocks `ensure()` until released; `raw_end(true)` mounts again through the manager |
| `storage_flash_mount(path)` | LittleFS on partition `CONFIG_STORAGE_FLASH_PARTITION` (`storage`) at `path` (NULL = `/data`). **Never formats.** `ESP_ERR_NOT_FOUND` without the partition, `ESP_FAIL` when it holds no mountable LittleFS (LittleFS logs "Corrupted dir pair"): the partition is left as it is and `storage_flash_state()` says `BLANK` or `CORRUPT` |
| `storage_flash_state()`, `storage_flash_state_str()` | `UNMOUNTED` · `READY` · `NO_PARTITION` · `BLANK` (both superblocks read as erased flash: never formatted, no files) · `CORRUPT` (data, but no mountable LittleFS) · `FAULT` |
| `storage_flash_format(STORAGE_CONFIRM_FORMAT)` | Formats the partition (all files lost); then call `storage_flash_mount()`. Call it only after asking the user ("Internal storage is damaged. Format it?", Cancel keeps running without `/data`); headless apps never call it on their own. `ESP_ERR_INVALID_ARG` without the token, `ESP_ERR_INVALID_STATE` while mounted. `CONFIG_STORAGE_FLASH_FORMAT_BLANK=y` (default off) lets the mount format a `BLANK` partition by itself |
| `storage_flash_info(&total, &used)` | |
| `storage_nvs_init()` | `nvs_flash_init()`. **Never erases.** A partition that is full (`ESP_ERR_NVS_NO_FREE_PAGES`) or from a newer NVS format (`ESP_ERR_NVS_NEW_VERSION_FOUND`, e.g. after flashing an older IDF build) returns that error and stays as it is; `storage_nvs_state()` is then `STORAGE_NVS_NEEDS_ERASE`. Run on without stored settings |
| `storage_nvs_state()`, `storage_nvs_state_str()` | `UNINIT` · `READY` · `NEEDS_ERASE` (usable only after an erase) · `FAULT` (no `nvs` partition, no memory, flash error) |
| `storage_nvs_erase(STORAGE_CONFIRM_ERASE)` | Erases **all** stored settings (Wi-Fi network, SD config, camera calibration, …) and initialises NVS again. Call it only after asking the user ("Settings storage cannot be read. Erase all settings?" with "Keep, run without settings" as the safe answer); headless apps never call it on their own. `ESP_ERR_INVALID_ARG` without the token |

**Who mounts the card.** `storage` owns it. Apps call `storage_sd_ensure()` and use plain paths;
they never need `storage_sd_mount()`. `storage_sd_mount()` / `storage_sd_unmount()` are for an
explicit user action: after `storage_sd_unmount()` ("safe to remove") `ensure()` leaves the card
alone until `storage_sd_mount()` is called again. A card swapped faster than the next `ensure()`
while the old one still answered CMD13 is not noticed (no card-detect pin).

Then use plain C files: `fopen("/sdcard/log.txt", "a")`, `fopen("/data/settings.json", "r")`, `opendir()`.

**Requirements**

- Partition table with a LittleFS partition for the internal flash, e.g.
  `storage, data, littlefs, , 1M` (see `examples/sd_files/partitions.csv`).
- `CONFIG_FATFS_LFN_HEAP=y` for long file names on the card (default ESP-IDF: 8.3 names only).
- `CONFIG_VFS_MAX_COUNT=16` when the app also uses the camera and Wi-Fi: every mount, esp_video
  device and lwIP takes a VFS slot; with the default 8, lwIP aborts at Wi-Fi start (`ESP_ERR_NO_MEM`).

**Shared SDMMC controller.** Slot 0 (microSD) and slot 1 (ESP32-C6, `net`) share one controller.
Mount/unmount take `board_sdmmc_lock()` (ESP-IDF's slot init is not thread-safe) and release
only slot 0 — verified on hardware: speed test, unmount and remount while Wi-Fi stays connected.

**Measured** (64 GB SR64G, 4-bit @ 20 MHz): write 4.5 MB/s, read 1.4 MB/s (4 MB file, 32 KB
chunks). 40 MHz is not tested (`CONFIG_STORAGE_SD_FREQ_KHZ`). SPI mode is not supported.

Example: `examples/sd_files`. LittleFS: `joltwallet/littlefs` (MIT) with littlefs (BSD-3-Clause).
