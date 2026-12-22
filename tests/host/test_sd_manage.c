/*
 * SPDX-FileCopyrightText: 2026 Akisa
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 */
/*
 * Host unit test for components/sd_manage/sd_manage.c (T-19, regression lock): sdm_format()
 * is the reference pattern of the confirm rule, so it must keep refusing without
 * SDM_CONFIRM_WIPE before it touches the card. The storage raw session, FatFs and heap_caps
 * are faked; the fakes count every call that could reach the card.
 */
#include "mini_test.h"

#include <stdlib.h>
#include <string.h>

#include "../../components/sd_manage/sd_manage.c"

/* ---- storage fakes ------------------------------------------------------- */
static sdmmc_card_t card = { .csd = { .capacity = 1 << 21, .sector_size = 512 }, .cid = { .name = "SD64G" } };
static esp_err_t raw_begin_ret, raw_end_ret;
static int raw_begin_calls, raw_end_calls;
static bool raw_end_remount;

esp_err_t storage_sd_raw_begin(sdmmc_card_t **c)
{
    raw_begin_calls++;
    if (raw_begin_ret == ESP_OK) {
        *c = &card;
    }
    return raw_begin_ret;
}
esp_err_t storage_sd_raw_end(bool remount)
{
    raw_end_calls++;
    raw_end_remount = remount;
    return raw_end_ret;
}
esp_err_t storage_sd_info(storage_sd_info_t *i)
{
    memset(i, 0, sizeof(*i));
    i->total_bytes = 1ull << 30;
    return ESP_OK;
}

/* ---- heap + FatFs fakes -------------------------------------------------- */
static int alloc_calls;
void *heap_caps_aligned_alloc(size_t align, size_t size, uint32_t caps)
{
    (void)align; (void)caps;
    alloc_calls++;
    return malloc(size);
}
void heap_caps_free(void *p) { free(p); }

static int fdisk_calls, mkfs_calls, diskio_regs;
static FRESULT mkfs_ret;
static BYTE mkfs_fmt;
esp_err_t ff_diskio_get_drive(BYTE *pdrv) { *pdrv = 0; return ESP_OK; }
void ff_diskio_register_sdmmc(unsigned char pdrv, sdmmc_card_t *c) { (void)pdrv; (void)c; diskio_regs++; }
void ff_diskio_register(BYTE pdrv, const ff_diskio_impl_t *impl) { (void)pdrv; (void)impl; }
FRESULT f_fdisk(BYTE pdrv, const LBA_t ptbl[], void *work) { (void)pdrv; (void)ptbl; (void)work; fdisk_calls++; return FR_OK; }
FRESULT f_mkfs(const TCHAR *path, const MKFS_PARM *opt, void *work, UINT len)
{
    (void)path; (void)work; (void)len;
    mkfs_calls++;
    mkfs_fmt = opt->fmt;
    return mkfs_ret;
}

static void reset(void)
{
    raw_begin_ret = raw_end_ret = ESP_OK;
    raw_begin_calls = raw_end_calls = alloc_calls = fdisk_calls = mkfs_calls = diskio_regs = 0;
    raw_end_remount = false;
    mkfs_ret = FR_OK;
    mkfs_fmt = 0;
}

static bool card_untouched(void)
{
    return raw_begin_calls == 0 && raw_end_calls == 0 && alloc_calls == 0 && diskio_regs == 0 &&
           fdisk_calls == 0 && mkfs_calls == 0;
}

static void test_refuses_without_token(void)
{
    reset();
    sdm_format_result_t r;
    memset(&r, 0xa5, sizeof(r));
    TEST_EQ(sdm_format(0, &r), ESP_ERR_INVALID_ARG);
    TEST_EQ(sdm_format(0, NULL), ESP_ERR_INVALID_ARG);
    TEST_EQ(sdm_format(SDM_CONFIRM_WIPE ^ 0x20, &r), ESP_ERR_INVALID_ARG);   /* "wIPE" */
    TEST_EQ(sdm_format(0x45524153u, &r), ESP_ERR_INVALID_ARG);              /* storage's NVS token */
    TEST_EQ(sdm_format(0x46524D54u, &r), ESP_ERR_INVALID_ARG);              /* storage's LittleFS token */
    TEST_TRUE(card_untouched());
    TEST_EQ(r.duration_ms, 0xa5a5a5a5u);             /* result left alone */
}

static void test_token_value(void)
{
    TEST_EQ(SDM_CONFIRM_WIPE, 0x57495045u);          /* "WIPE": changing it breaks callers silently */
}

static void test_mounted_card_refused_by_raw_begin(void)
{
    reset();
    raw_begin_ret = ESP_ERR_INVALID_STATE;           /* storage: card mounted, unmount first */
    TEST_EQ(sdm_format(SDM_CONFIRM_WIPE, NULL), ESP_ERR_INVALID_STATE);
    TEST_EQ(fdisk_calls, 0);
    TEST_EQ(mkfs_calls, 0);
    TEST_EQ(raw_end_calls, 0);
}

static void test_with_token_formats_fat32_and_remounts(void)
{
    reset();
    sdm_format_result_t r;
    TEST_EQ(sdm_format(SDM_CONFIRM_WIPE, &r), ESP_OK);
    TEST_EQ(fdisk_calls, 1);
    TEST_EQ(mkfs_calls, 1);
    TEST_EQ(mkfs_fmt, FM_FAT32);
    TEST_EQ(raw_end_calls, 1);
    TEST_TRUE(raw_end_remount);
    TEST_EQ(r.remount, ESP_OK);
    TEST_TRUE(r.capacity_bytes == (1ull << 30));
}

static void test_mkfs_failure_gives_card_back_without_remount(void)
{
    reset();
    mkfs_ret = FR_MKFS_ABORTED;
    TEST_EQ(sdm_format(SDM_CONFIRM_WIPE, NULL), ESP_FAIL);
    TEST_EQ(raw_end_calls, 1);
    TEST_FALSE(raw_end_remount);
}

int main(void)
{
    SUITE("test_sd_manage");
    test_refuses_without_token();
    test_token_value();
    test_mounted_card_refused_by_raw_begin();
    test_with_token_formats_fat32_and_remounts();
    test_mkfs_failure_gives_card_back_without_remount();
    TALLY("test_sd_manage");
}
