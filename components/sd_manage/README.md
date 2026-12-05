# sd_manage — microSD workshop (format)

Destructive card maintenance for tools that a user drives on purpose (the diagnostics app).
**Apps do not link it.** The card stays owned by `storage`: `sd_manage` borrows it through
`storage_sd_raw_begin()` / `storage_sd_raw_end()`.

| Function | Notes |
|---|---|
| `sdm_format(SDM_CONFIRM_WIPE, &result)` | Wipes the whole card: fresh MBR with one partition, **FAT32** (forced, 2 FATs, 16 KB clusters), then mounts it again through the storage manager. Works on factory exFAT cards that never mount. Refuses while the card is mounted (`ESP_ERR_INVALID_STATE`, unmount first) and without the confirm token (`ESP_ERR_INVALID_ARG`). Blocks for the whole format: call it from a task of its own |

Why a raw path: ESP-IDF's `esp_vfs_fat_sdcard_format_cfg()` only formats a card that is already
mounted, and exFAT is compiled out of ESP-IDF's FatFs (`FF_FS_EXFAT = 0`), so a factory SDXC card
never mounts. The sequence (`f_fdisk` → `f_mkfs`) is the one ESP-IDF uses internally when
`format_if_mount_failed` is set, with `FM_FAT32` instead of `FM_ANY`. The result is a standard
MBR/FAT32 card that Windows, Linux and macOS read directly.

Limits: 32-bit LBA in ESP-IDF's FatFs (`FF_LBA64 = 0`), so cards up to 2 TiB; very small cards
cannot hold FAT32 (`f_mkfs` fails, `ESP_FAIL`). No volume label is written.

In the diagnostics app: console command `sd format --confirm` (`tools/tab5_console.py`).
