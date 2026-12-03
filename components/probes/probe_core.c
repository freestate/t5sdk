/*
 * Core probes: ESP32-P4 identity, 16 MB flash, 32 MB PSRAM size + pattern test.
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

static void chip(void)
{
    int64_t t0 = esp_timer_get_time();
    esp_chip_info_t ci;
    esp_chip_info(&ci);
    uint8_t mac[6] = {0};
    esp_efuse_mac_get_default(mac);
    ESP_LOGI(TAG, "model=%d cores=%d rev=v%d.%d features=0x%08" PRIx32 " cpu=%d MHz IDF=%s",
             ci.model, ci.cores, ci.revision / 100, ci.revision % 100, ci.features,
             CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ, esp_get_idf_version());
    ESP_LOGI(TAG, "base MAC %02X:%02X:%02X:%02X:%02X:%02X",
             mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);

    if (ci.model != CHIP_ESP32P4) {
        post_add(G, "SoC", POST_FAIL, ms_since(t0), "unexpected chip model %d", ci.model);
        return;
    }
    post_add(G, "SoC ESP32-P4", POST_OK, ms_since(t0), "rev v%d.%d, %d cores @ %d MHz",
             ci.revision / 100, ci.revision % 100, ci.cores, CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ);
}

static void flash(void)
{
    int64_t t0 = esp_timer_get_time();
    uint32_t size = 0, id = 0;
    esp_err_t e = esp_flash_get_size(NULL, &size);
    esp_flash_read_id(NULL, &id);
    if (e != ESP_OK) {
        post_add(G, "Flash", POST_FAIL, ms_since(t0), "size query failed: %s", esp_err_to_name(e));
        return;
    }
    ESP_LOGI(TAG, "flash JEDEC id 0x%06" PRIx32 ", %" PRIu32 " bytes", id, size);
    post_add(G, "Flash 16MB", size == EXPECT_FLASH_BYTES ? POST_OK : POST_WARN, ms_since(t0),
             "%" PRIu32 " MB detected, JEDEC %06" PRIX32, size >> 20, id);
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
            ESP_LOGE(TAG, "PSRAM mismatch @%p: got 0x%08" PRIx32 " want 0x%08" PRIx32,
                     &buf[i], buf[i], want);
            return false;
        }
    }
    return true;
}

static void psram(void)
{
    int64_t t0 = esp_timer_get_time();
    if (!esp_psram_is_initialized()) {
        post_add(G, "PSRAM 32MB", POST_FAIL, ms_since(t0), "not initialised / not found");
        post_add(G, "PSRAM test", POST_SKIPPED, 0, "no PSRAM");
        return;
    }
    size_t sz = esp_psram_get_size();
    size_t heap = heap_caps_get_total_size(MALLOC_CAP_SPIRAM);
    size_t free_ = heap_caps_get_free_size(MALLOC_CAP_SPIRAM);
    ESP_LOGI(TAG, "PSRAM %u bytes, heap total %u free %u largest %u", (unsigned)sz, (unsigned)heap,
             (unsigned)free_, (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM));
    post_add(G, "PSRAM 32MB", sz == EXPECT_PSRAM_BYTES ? POST_OK : POST_WARN, ms_since(t0),
             "%u MB, heap %u KB free", (unsigned)(sz >> 20), (unsigned)(free_ >> 10));

    /* allocation + pattern test */
    t0 = esp_timer_get_time();
    size_t bytes = (size_t)CONFIG_POST_PSRAM_TEST_KB * 1024;
    uint32_t *buf = heap_caps_aligned_alloc(128, bytes, MALLOC_CAP_SPIRAM);
    if (!buf) {
        post_add(G, "PSRAM test", POST_FAIL, ms_since(t0), "alloc of %u KB failed", (unsigned)(bytes >> 10));
        return;
    }
    bool ok = pattern_pass(buf, bytes / 4, 0xA5A5A5A5u) && pattern_pass(buf, bytes / 4, 0x5A5A5A5Au);
    heap_caps_free(buf);
    uint32_t dt = ms_since(t0);
    if (ok) {
        post_add(G, "PSRAM test", POST_OK, dt, "%u KB alloc+write+verify, %u MB/s",
                 (unsigned)(bytes >> 10), dt ? (unsigned)((bytes * 4 / 1024) / dt * 1000 / 1024) : 0);
    } else {
        post_add(G, "PSRAM test", POST_FAIL, dt, "pattern mismatch in %u KB", (unsigned)(bytes >> 10));
    }
}

void probe_core(void *arg)
{
    (void)arg;
    chip();
    flash();
    psram();
}
