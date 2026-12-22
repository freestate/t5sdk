/*
 * SPDX-FileCopyrightText: 2026 Akisa
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 */
/*
 * Host unit test for components/storage/storage_flash.c (T-12, review F3-20):
 *   - storage_flash_mount() mounts with format_if_mount_failed = false and never formats
 *   - a failed mount is reported as BLANK (both LittleFS superblocks read as erased flash,
 *     0xFF) or CORRUPT (anything else), without touching the partition
 *   - storage_flash_format() refuses without STORAGE_CONFIRM_FORMAT and while mounted
 * The partition is a RAM image; esp_littlefs and esp_partition are faked.
 */
#include "mini_test.h"

#include <string.h>

#include "../../components/storage/storage_flash.c"

/* ---- FreeRTOS fakes (single-threaded) ------------------------------------ */
static int sem_dummy;
SemaphoreHandle_t xSemaphoreCreateMutexStatic(StaticSemaphore_t *buf) { (void)buf; return (SemaphoreHandle_t)&sem_dummy; }
BaseType_t xSemaphoreTake(SemaphoreHandle_t s, TickType_t t) { (void)s; (void)t; return pdTRUE; }
BaseType_t xSemaphoreGive(SemaphoreHandle_t s) { (void)s; return pdTRUE; }

/* ---- esp_partition fakes: a 64 KB partition in RAM ------------------------ */
#define PART_SIZE (64 * 1024)
static uint8_t flash[PART_SIZE];
static bool part_present = true;
static esp_err_t read_ret = ESP_OK;
static int read_calls;
static const esp_partition_t k_part = {
    .type = ESP_PARTITION_TYPE_DATA, .subtype = ESP_PARTITION_SUBTYPE_DATA_LITTLEFS,
    .address = 0x610000, .size = PART_SIZE, .erase_size = 4096, .label = "storage",
};

const esp_partition_t *esp_partition_find_first(esp_partition_type_t type, esp_partition_subtype_t subtype,
                                                const char *label)
{
    (void)type; (void)subtype;
    return part_present && strcmp(label, k_part.label) == 0 ? &k_part : NULL;
}

esp_err_t esp_partition_read(const esp_partition_t *p, size_t off, void *dst, size_t size)
{
    read_calls++;
    if (p != &k_part || off + size > p->size) {
        return ESP_ERR_INVALID_SIZE;
    }
    if (read_ret != ESP_OK) {
        return read_ret;
    }
    memcpy(dst, flash + off, size);
    return ESP_OK;
}

/* ---- esp_littlefs fakes --------------------------------------------------- */
static esp_err_t register_ret;
static int register_calls, unregister_calls, format_calls;
static esp_vfs_littlefs_conf_t last_conf;
static char last_base[32], format_label[20];

esp_err_t esp_vfs_littlefs_register(const esp_vfs_littlefs_conf_t *conf)
{
    register_calls++;
    last_conf = *conf;
    strncpy(last_base, conf->base_path, sizeof(last_base) - 1);
    return register_ret;
}
esp_err_t esp_vfs_littlefs_unregister(const char *label) { (void)label; unregister_calls++; return ESP_OK; }
esp_err_t esp_littlefs_format(const char *label)
{
    format_calls++;
    strncpy(format_label, label, sizeof(format_label) - 1);
    memset(flash, 0, 2 * 4096);          /* "a LittleFS now" */
    return ESP_OK;
}
esp_err_t esp_littlefs_info(const char *label, size_t *total, size_t *used)
{
    (void)label;
    *total = PART_SIZE;
    *used = 8192;
    return ESP_OK;
}

static void reset(esp_err_t reg)
{
    if (s_mounted) {
        storage_flash_unmount();
    }
    part_present = true;
    read_ret = ESP_OK;
    register_ret = reg;
    register_calls = unregister_calls = format_calls = read_calls = 0;
    memset(&last_conf, 0, sizeof(last_conf));
    last_conf.format_if_mount_failed = 1;            /* must be cleared by the mount */
    memset(flash, 0x5a, sizeof(flash));              /* some old content */
}

static void test_state_before_mount(void)
{
    TEST_EQ(storage_flash_state(), STORAGE_FLASH_UNMOUNTED);
    TEST_FALSE(storage_flash_mounted());
}

static void test_no_partition(void)
{
    reset(ESP_OK);
    part_present = false;
    TEST_EQ(storage_flash_mount(NULL), ESP_ERR_NOT_FOUND);
    TEST_EQ(storage_flash_state(), STORAGE_FLASH_NO_PARTITION);
    TEST_EQ(register_calls, 0);
}

static void test_mount_ok_never_formats(void)
{
    reset(ESP_OK);
    TEST_EQ(storage_flash_mount(NULL), ESP_OK);
    TEST_EQ(register_calls, 1);
    TEST_EQ(last_conf.format_if_mount_failed, 0);
    TEST_TRUE(strcmp(last_base, "/data") == 0);
    TEST_TRUE(strcmp(last_conf.partition_label, "storage") == 0);
    TEST_EQ(storage_flash_state(), STORAGE_FLASH_READY);
    TEST_TRUE(storage_flash_mounted());
    TEST_EQ(storage_flash_mount(NULL), ESP_ERR_INVALID_STATE);   /* already mounted */
    TEST_EQ(storage_flash_unmount(), ESP_OK);
    TEST_EQ(storage_flash_state(), STORAGE_FLASH_UNMOUNTED);
}

static void test_corrupt_not_formatted(void)
{
    reset(ESP_FAIL);                                 /* lfs_mount failed */
    TEST_EQ(storage_flash_mount("/x"), ESP_FAIL);
    TEST_EQ(last_conf.format_if_mount_failed, 0);
    TEST_EQ(storage_flash_state(), STORAGE_FLASH_CORRUPT);
    TEST_EQ(format_calls, 0);
    TEST_FALSE(storage_flash_mounted());
    TEST_EQ(flash[0], 0x5a);                         /* data untouched */
}

static void test_blank_reported(void)
{
    reset(ESP_FAIL);
    memset(flash, 0xff, sizeof(flash));              /* erased flash, never formatted */
    TEST_EQ(storage_flash_mount(NULL), ESP_FAIL);
    TEST_EQ(storage_flash_state(), STORAGE_FLASH_BLANK);
    TEST_EQ(format_calls, 0);                        /* blank is asked about too (default) */
}

static void test_one_byte_in_superblock_is_corrupt(void)
{
    reset(ESP_FAIL);
    memset(flash, 0xff, sizeof(flash));
    flash[2 * 4096 - 1] = 0xfe;                      /* last byte of block 1 */
    TEST_EQ(storage_flash_mount(NULL), ESP_FAIL);
    TEST_EQ(storage_flash_state(), STORAGE_FLASH_CORRUPT);
}

static void test_only_superblocks_checked(void)
{
    reset(ESP_FAIL);
    memset(flash, 0xff, 2 * 4096);                   /* blocks 0+1 erased, block 2.. old data */
    TEST_EQ(storage_flash_mount(NULL), ESP_FAIL);
    TEST_EQ(storage_flash_state(), STORAGE_FLASH_BLANK);
}

static void test_read_error_is_fault(void)
{
    reset(ESP_FAIL);
    read_ret = ESP_ERR_TIMEOUT;
    TEST_EQ(storage_flash_mount(NULL), ESP_FAIL);
    TEST_EQ(storage_flash_state(), STORAGE_FLASH_FAULT);
    TEST_EQ(format_calls, 0);
}

static void test_other_error_is_fault(void)
{
    reset(ESP_ERR_NO_MEM);
    TEST_EQ(storage_flash_mount(NULL), ESP_ERR_NO_MEM);
    TEST_EQ(storage_flash_state(), STORAGE_FLASH_FAULT);
    TEST_EQ(read_calls, 0);                          /* no classification: not a mount failure */
}

static void test_format_refuses_without_token(void)
{
    reset(ESP_FAIL);
    storage_flash_mount(NULL);
    TEST_EQ(storage_flash_format(0), ESP_ERR_INVALID_ARG);
    TEST_EQ(storage_flash_format(STORAGE_CONFIRM_ERASE), ESP_ERR_INVALID_ARG);   /* the NVS token */
    TEST_EQ(storage_flash_format(0x57495045u), ESP_ERR_INVALID_ARG);             /* SDM_CONFIRM_WIPE */
    TEST_EQ(format_calls, 0);
    TEST_EQ(storage_flash_state(), STORAGE_FLASH_CORRUPT);
}

static void test_format_refuses_while_mounted(void)
{
    reset(ESP_OK);
    storage_flash_mount(NULL);
    TEST_EQ(storage_flash_format(STORAGE_CONFIRM_FORMAT), ESP_ERR_INVALID_STATE);
    TEST_EQ(format_calls, 0);
    TEST_TRUE(storage_flash_mounted());
}

static void test_format_without_partition(void)
{
    reset(ESP_OK);
    part_present = false;
    TEST_EQ(storage_flash_format(STORAGE_CONFIRM_FORMAT), ESP_ERR_NOT_FOUND);
    TEST_EQ(format_calls, 0);
}

static void test_format_with_token_then_mount(void)
{
    reset(ESP_FAIL);
    storage_flash_mount(NULL);
    TEST_EQ(storage_flash_state(), STORAGE_FLASH_CORRUPT);
    TEST_EQ(storage_flash_format(STORAGE_CONFIRM_FORMAT), ESP_OK);
    TEST_EQ(format_calls, 1);
    TEST_TRUE(strcmp(format_label, "storage") == 0);
    TEST_EQ(storage_flash_state(), STORAGE_FLASH_UNMOUNTED);
    TEST_FALSE(storage_flash_mounted());             /* the caller mounts */
    register_ret = ESP_OK;
    TEST_EQ(storage_flash_mount(NULL), ESP_OK);
    TEST_EQ(storage_flash_state(), STORAGE_FLASH_READY);
}

static void test_state_str(void)
{
    TEST_TRUE(strcmp(storage_flash_state_str(STORAGE_FLASH_UNMOUNTED), "unmounted") == 0);
    TEST_TRUE(strcmp(storage_flash_state_str(STORAGE_FLASH_READY), "ready") == 0);
    TEST_TRUE(strcmp(storage_flash_state_str(STORAGE_FLASH_NO_PARTITION), "no partition") == 0);
    TEST_TRUE(strcmp(storage_flash_state_str(STORAGE_FLASH_BLANK), "blank (never formatted)") == 0);
    TEST_TRUE(strcmp(storage_flash_state_str(STORAGE_FLASH_CORRUPT), "damaged") == 0);
    TEST_TRUE(strcmp(storage_flash_state_str(STORAGE_FLASH_FAULT), "fault") == 0);
    TEST_TRUE(strcmp(storage_flash_state_str((storage_flash_state_t)99), "?") == 0);
}

int main(void)
{
    SUITE("test_storage_flash");
    test_state_before_mount();
    test_no_partition();
    test_mount_ok_never_formats();
    test_corrupt_not_formatted();
    test_blank_reported();
    test_one_byte_in_superblock_is_corrupt();
    test_only_superblocks_checked();
    test_read_error_is_fault();
    test_other_error_is_fault();
    test_format_refuses_without_token();
    test_format_refuses_while_mounted();
    test_format_without_partition();
    test_format_with_token_then_mount();
    test_state_str();
    TALLY("test_storage_flash");
}
