# storage — microSD (FAT), internal flash (LittleFS), NVS

| Function | Notes |
|---|---|
| `storage_sd_mount(path)` | Powers the card (LDO_VO4), mounts its FAT volume at `path` (NULL = `/sdcard`). **Never formats a card.** `ESP_ERR_TIMEOUT` no card, `ESP_FAIL` no FAT volume |
| `storage_sd_unmount()` | Unmount + power down. Call before the card is removed |
| `storage_sd_info(&i)` | Name, capacity, FAT size / free, bus width and clock |
| `storage_sd_check()` | Asks the card (CMD13). Gone → unmounts, `ESP_ERR_NOT_FOUND`. The Tab5 has **no card-detect pin**: call it periodically (the diagnostics app does it every second while the item is shown) |
| `storage_flash_mount(path)` | LittleFS on partition `CONFIG_STORAGE_FLASH_PARTITION` (`storage`) at `path` (NULL = `/data`); formats an empty partition on the first mount (LittleFS logs "Corrupted dir pair" once — expected). `ESP_ERR_NOT_FOUND` without the partition |
| `storage_flash_info(&total, &used)` | |
| `storage_nvs_init()` | `nvs_flash_init()`, erases and retries when the partition is full or from a newer format |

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
