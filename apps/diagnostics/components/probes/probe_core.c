/*
 * SPDX-FileCopyrightText: 2026 Akisa
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 */
/*
 * Core items: SoC, Flash, PSRAM (size check + pattern test merged).
 */
#include <inttypes.h>
#include "probes.h"
#include "post_report.h"
#include "esp_log.h"
#include "esp_chip_info.h"
#include "esp_mac.h"
#include "esp_flash.h"
#include "esp_psram.h"
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "esp_cache.h"
#include "esp_system.h"
#include "esp_partition.h"
#include "esp_app_desc.h"
#include "esp_idf_version.h"
#include "sdkconfig.h"

static const char *TAG = "probe.core";
static const char *G = "Core";

#define EXPECT_FLASH_BYTES  (16u * 1024 * 1024)
#define EXPECT_PSRAM_BYTES  (32u * 1024 * 1024)

static uint32_t ms_since(int64_t t0)
{
    return (uint32_t)((esp_timer_get_time() - t0) / 1000);
}

static const char *reset_reason_str(esp_reset_reason_t r)
{
    switch (r) {
    case ESP_RST_POWERON:   return "power-on";
    case ESP_RST_EXT:       return "external pin";
    case ESP_RST_SW:        return "software";
    case ESP_RST_PANIC:     return "panic";
    case ESP_RST_INT_WDT:   return "interrupt WDT";
    case ESP_RST_TASK_WDT:  return "task WDT";
    case ESP_RST_WDT:       return "other WDT";
    case ESP_RST_DEEPSLEEP: return "deep sleep";
    case ESP_RST_BROWNOUT:  return "brownout";
    case ESP_RST_USB:       return "USB";
    case ESP_RST_JTAG:      return "JTAG";
    default:                return "unknown";
    }
}

static void soc(void)
{
    int64_t t0 = esp_timer_get_time();
    int it = post_item(G, "SoC");
    esp_chip_info_t ci;
    esp_chip_info(&ci);
    uint8_t mac[6] = {0};
    esp_efuse_mac_get_default(mac);
    const esp_app_desc_t *app = esp_app_get_description();

    post_check(it, ci.model == CHIP_ESP32P4 ? POST_OK : POST_FAIL, "Model",
               ci.model == CHIP_ESP32P4 ? "ESP32-P4" : "unexpected (%d)", ci.model);
    post_fact(it, "Revision", "v%d.%d", ci.revision / 100, ci.revision % 100);
    post_fact(it, "Cores", "%d (RISC-V HP)", ci.cores);
    post_fact(it, "CPU clock", "%d MHz", CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ);
    post_fact(it, "Base MAC", "%02X:%02X:%02X:%02X:%02X:%02X", mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
    post_fact(it, "Reset reason", "%s", reset_reason_str(esp_reset_reason()));
    post_fact(it, "Internal RAM", "%u KB free", (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) >> 10));
    post_fact(it, "ESP-IDF", "%s", esp_get_idf_version());
    post_fact(it, "Firmware", "%s %s", app->project_name, app->version);
    post_fact(it, "Built", "%s %s", app->date, app->time);
    post_fact(it, "Licence", "PolyForm NC 1.0.0, see notices");
    post_fact(it, "Notices", "github.com/freestate/tm5os");
    post_add(G, "SoC", POST_OK, ms_since(t0), "ESP32-P4 v%d.%d, %d cores @ %d MHz",
             ci.revision / 100, ci.revision % 100, ci.cores, CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ);
}

static void flash(void)
{
    int64_t t0 = esp_timer_get_time();
    int it = post_item(G, "Flash");
    uint32_t size = 0, id = 0;
    esp_err_t e = esp_flash_get_size(NULL, &size);
    esp_flash_read_id(NULL, &id);
    if (e != ESP_OK) {
        post_check(it, POST_FAIL, "Size", "query failed: %s", esp_err_to_name(e));
        post_add(G, "Flash", POST_FAIL, ms_since(t0), "size query failed");
        return;
    }
    post_check(it, size == EXPECT_FLASH_BYTES ? POST_OK : POST_WARN, "Size", "%" PRIu32 " MB (expect 16)", size >> 20);
    post_fact(it, "JEDEC ID", "%06" PRIX32 " (mfr 0x%02" PRIX32 ")", id, id >> 16);
    post_fact(it, "Mode / clock", "%s @ %s", CONFIG_ESPTOOLPY_FLASHMODE, CONFIG_ESPTOOLPY_FLASHFREQ);

    /* partition table */
    esp_partition_iterator_t pi = esp_partition_find(ESP_PARTITION_TYPE_ANY, ESP_PARTITION_SUBTYPE_ANY, NULL);
    int np = 0;
    for (; pi && np < 8; pi = esp_partition_next(pi), np++) {
        const esp_partition_t *p = esp_partition_get(pi);
        char label[20];
        snprintf(label, sizeof(label), "Part %.14s", p->label);
        post_fact(it, label, "%s @0x%06" PRIX32 " %" PRIu32 " KB",
                  p->type == ESP_PARTITION_TYPE_APP ? "app" : "data", p->address, p->size >> 10);
    }
    esp_partition_iterator_release(pi);
    post_add(G, "Flash", POST_OK, ms_since(t0), "%" PRIu32 " MB, JEDEC %06" PRIX32 ", %d partitions",
             size >> 20, id, np);
}

static bool pattern_pass(uint32_t *buf, size_t words, uint32_t seed)
{
    for (size_t i = 0; i < words; i++) {
        buf[i] = (uint32_t)i * 2654435761u ^ seed;
    }
    /* push to PSRAM and drop cached copies so the verify really reads PSRAM */
    esp_cache_msync(buf, words * 4, ESP_CACHE_MSYNC_FLAG_DIR_C2M | ESP_CACHE_MSYNC_FLAG_INVALIDATE);
    for (size_t i = 0; i < words; i++) {
        uint32_t want = (uint32_t)i * 2654435761u ^ seed;
        if (buf[i] != want) {
            ESP_LOGE(TAG, "PSRAM mismatch @%p: got 0x%08" PRIx32 " want 0x%08" PRIx32, &buf[i], buf[i], want);
            return false;
        }
    }
    return true;
}

static void psram(void)
{
    int64_t t0 = esp_timer_get_time();
    int it = post_item(G, "PSRAM");
    if (!esp_psram_is_initialized()) {
        post_check(it, POST_FAIL, "Size", "not found / init failed");
        post_check(it, POST_SKIPPED, "Pattern test", "no PSRAM");
        post_add(G, "PSRAM", POST_FAIL, ms_since(t0), "not found");
        return;
    }
    size_t sz = esp_psram_get_size();
    post_check(it, sz == EXPECT_PSRAM_BYTES ? POST_OK : POST_WARN, "Size", "%u MB (expect 32)", (unsigned)(sz >> 20));
#if CONFIG_SPIRAM_SPEED_200M
    post_fact(it, "Clock", "200 MHz, AP HEX (16-line)");
#else
    post_fact(it, "Clock", "%d MHz", CONFIG_SPIRAM_SPEED);
#endif
    post_fact(it, "Heap total", "%u KB", (unsigned)(heap_caps_get_total_size(MALLOC_CAP_SPIRAM) >> 10));
    post_fact(it, "Heap free", "%u KB", (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) >> 10));
    post_fact(it, "Largest block", "%u KB", (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM) >> 10));

    /* allocation + pattern test */
    int64_t t1 = esp_timer_get_time();
    size_t bytes = (size_t)CONFIG_POST_PSRAM_TEST_KB * 1024;
    uint32_t *buf = heap_caps_aligned_alloc(128, bytes, MALLOC_CAP_SPIRAM);
    if (!buf) {
        post_check(it, POST_FAIL, "Pattern test", "alloc of %u KB failed", (unsigned)(bytes >> 10));
    } else {
        bool ok = pattern_pass(buf, bytes / 4, 0xA5A5A5A5u) &&
                  (post_probe_cancelled() || pattern_pass(buf, bytes / 4, 0x5A5A5A5Au));
        heap_caps_free(buf);
        uint32_t dt = ms_since(t1);
        unsigned mbs = dt ? (unsigned)((uint64_t)bytes * 4 * 1000 / dt / (1024 * 1024)) : 0;
        post_check(it, ok ? POST_OK : POST_FAIL, "Pattern test", "%u KB x2 %s in %lu ms",
                   (unsigned)(bytes >> 10), ok ? "passed" : "FAILED", (unsigned long)dt);
        post_fact(it, "Throughput", "%u MB/s (write+verify)", mbs);
    }
    post_fact(it, "Min ever free", "%u KB", (unsigned)(heap_caps_get_minimum_free_size(MALLOC_CAP_SPIRAM) >> 10));
    post_add(G, "PSRAM", POST_OK, ms_since(t0), "%u MB @200 MHz, %u KB test",
             (unsigned)(sz >> 20), (unsigned)(bytes >> 10));
}

void probe_core(void *arg)
{
    (void)arg;
    soc();
    if (!post_probe_cancelled()) {
        flash();
    }
    if (!post_probe_cancelled()) {
        psram();
    }
}
