# How to store files (microSD and internal flash)

Example: [`examples/sd_files`](../../examples/sd_files) — a boot counter on the internal flash,
and a file written to and read back from the microSD card, with hot-plug.

| Where | Filesystem | Path | Use it for |
|---|---|---|---|
| microSD card | FAT (readable on a PC) | `/sdcard` | Logs, recordings, pictures, data to take away |
| Internal flash | LittleFS (power-loss safe) | `/data` | Settings, small databases, anything the app must keep |
| NVS | key/value | — | A few settings (`nvs_set_u8`, ...) |

## 1. Add the component

- `CMakeLists.txt`: add `${SDK}/storage`; `main/CMakeLists.txt`: `PRIV_REQUIRES … storage`.
- `sdkconfig.defaults`: `CONFIG_FATFS_LFN_HEAP=y` (long file names), and with camera + Wi-Fi
  also `CONFIG_VFS_MAX_COUNT=16`.
- For `/data`: a partition table with a LittleFS partition named `storage`:

  ```
  # Name,     Type, SubType,  Offset,   Size
  nvs,        data, nvs,      0x9000,   0x6000
  phy_init,   data, phy,      0xf000,   0x1000
  factory,    app,  factory,  0x10000,  4M
  storage,    data, littlefs, ,         1M
  ```

  plus `CONFIG_PARTITION_TABLE_CUSTOM=y` and `CONFIG_PARTITION_TABLE_CUSTOM_FILENAME="partitions.csv"`.

## 2. Mount and use

```c
ESP_ERROR_CHECK(tab5_init(NULL));
if (storage_nvs_init() != ESP_OK) {         // never erases: an unreadable NVS stays as it is
    // run on without stored settings; erase only after the user agreed:
    // storage_nvs_erase(STORAGE_CONFIRM_ERASE)  (see storage_nvs_state())
}
if (storage_flash_mount(NULL) != ESP_OK) { // /data; never formats (see below)
    // storage_flash_state(): BLANK (never formatted) or CORRUPT (damaged): run on without /data
}
if (storage_sd_ensure() == ESP_OK) {       // mounts /sdcard if a card is in; never formats it
    FILE *f = fopen("/sdcard/log.txt", "a");
    fprintf(f, "hello\n");
    fclose(f);
}
```

Everything after the mount is standard C (`fopen`, `fread`, `opendir`, `remove`, `rename`).

## 3. Card removed?

The `storage` component owns the card; your app does not mount it. The Tab5 has no card-detect
pin, so call `storage_sd_ensure()` every second or two from a task of your own (not the UI loop:
without a card it waits for the card-init timeout). It unmounts a card that stopped answering and
mounts one that was inserted. To hear about it, subscribe:

```c
static void on_card(storage_sd_event_t ev, void *arg)
{
    // STORAGE_SD_EV_READY, STORAGE_SD_EV_CHANGED (a different card), STORAGE_SD_EV_GONE
}
storage_sd_on_event(on_card, NULL);
```

For a "safe to remove" button call `storage_sd_unmount()` after closing your files: `ensure()` then
leaves the card alone until `storage_sd_mount()` is called. Auto-mount and the bus clock are
runtime settings in NVS (`storage_sd_config_set()`). `examples/sd_files` shows the whole loop.

## Internal flash not mountable?

`storage_flash_mount()` never formats. A partition that has never been formatted reports
`STORAGE_FLASH_BLANK`, a damaged one `STORAGE_FLASH_CORRUPT`; both stay as they are and the call
returns `ESP_FAIL`. An app with a screen asks ("Internal storage is damaged. Format it? All files
will be lost." with Cancel as the safe answer) and only on yes calls
`storage_flash_format(STORAGE_CONFIRM_FORMAT)`, then `storage_flash_mount(NULL)` again — the
diagnostics app does this on Core > Storage. A headless app logs it and runs on without `/data`.
`CONFIG_STORAGE_FLASH_FORMAT_BLANK=y` lets the mount format a **blank** partition by itself (it has
no files to lose); a damaged one is never formatted without the app.

## Good to know

- Mounting the card does not disturb Wi-Fi, although both use the same SDMMC controller.
- Measured: write ~4.5 MB/s, read ~1.4 MB/s at 20 MHz. Write in chunks of 16–32 KB.
- A card without a readable FAT volume is never formatted by the SDK (`ESP_FAIL`): format it as
  FAT32 on a PC.
