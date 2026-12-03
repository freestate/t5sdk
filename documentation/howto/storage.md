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
ESP_ERROR_CHECK(storage_nvs_init());
storage_flash_mount(NULL);                 // /data, formatted on the first boot
if (storage_sd_mount(NULL) == ESP_OK) {    // /sdcard; never formats the card
    FILE *f = fopen("/sdcard/log.txt", "a");
    fprintf(f, "hello\n");
    fclose(f);
}
```

Everything after the mount is standard C (`fopen`, `fread`, `opendir`, `remove`, `rename`).

## 3. Card removed?

The Tab5 has no card-detect pin. Call `storage_sd_check()` every second or two: if the card is
gone it unmounts and returns `ESP_ERR_NOT_FOUND`; then try `storage_sd_mount()` again later.
Close your files before calling `storage_sd_unmount()`, and unmount before the user pulls the card.

## Good to know

- Mounting the card does not disturb Wi-Fi, although both use the same SDMMC controller.
- Measured: write ~4.5 MB/s, read ~1.4 MB/s at 20 MHz. Write in chunks of 16–32 KB.
- A card without a readable FAT volume is never formatted by the SDK (`ESP_FAIL`): format it as
  FAT32 on a PC.
