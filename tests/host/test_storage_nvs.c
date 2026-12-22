/*
 * SPDX-FileCopyrightText: 2026 Akisa
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 */
/*
 * Host unit test for components/storage/storage_nvs.c (T-11, review F3-28):
 *   - storage_nvs_init() never erases: NO_FREE_PAGES / NEW_VERSION_FOUND come back as
 *     the error, the state says NEEDS_ERASE, the partition is left alone
 *   - storage_nvs_erase() refuses without STORAGE_CONFIRM_ERASE and erases + re-inits with it
 * nvs_flash is faked: the fakes count calls and return programmed results.
 */
#include "mini_test.h"

#include <string.h>

#include "../../components/storage/storage_nvs.c"

/* ---- nvs_flash fakes ---------------------------------------------------- */
static esp_err_t init_ret[4];      /* result of the 1st, 2nd, ... nvs_flash_init() */
static int init_calls, erase_calls, deinit_calls;
static esp_err_t erase_ret;

esp_err_t nvs_flash_init(void)
{
    esp_err_t e = init_ret[init_calls < 4 ? init_calls : 3];
    init_calls++;
    return e;
}
esp_err_t nvs_flash_erase(void) { erase_calls++; return erase_ret; }
esp_err_t nvs_flash_deinit(void) { deinit_calls++; return ESP_OK; }

static void reset(esp_err_t first, esp_err_t second)
{
    init_ret[0] = first;
    init_ret[1] = init_ret[2] = init_ret[3] = second;
    init_calls = erase_calls = deinit_calls = 0;
    erase_ret = ESP_OK;
}

static void test_state_before_init(void)
{
    TEST_EQ(storage_nvs_state(), STORAGE_NVS_UNINIT);
}

static void test_init_ok(void)
{
    reset(ESP_OK, ESP_OK);
    TEST_EQ(storage_nvs_init(), ESP_OK);
    TEST_EQ(storage_nvs_state(), STORAGE_NVS_READY);
    TEST_EQ(erase_calls, 0);
}

static void test_init_no_free_pages_does_not_erase(void)
{
    reset(ESP_ERR_NVS_NO_FREE_PAGES, ESP_OK);
    TEST_EQ(storage_nvs_init(), ESP_ERR_NVS_NO_FREE_PAGES);
    TEST_EQ(storage_nvs_state(), STORAGE_NVS_NEEDS_ERASE);
    TEST_EQ(erase_calls, 0);
    TEST_EQ(init_calls, 1);              /* no retry behind the caller's back */
}

static void test_init_new_version_does_not_erase(void)
{
    reset(ESP_ERR_NVS_NEW_VERSION_FOUND, ESP_OK);
    TEST_EQ(storage_nvs_init(), ESP_ERR_NVS_NEW_VERSION_FOUND);
    TEST_EQ(storage_nvs_state(), STORAGE_NVS_NEEDS_ERASE);
    TEST_EQ(erase_calls, 0);
}

static void test_init_other_error_is_fault(void)
{
    reset(ESP_ERR_NOT_FOUND, ESP_OK);    /* no "nvs" partition */
    TEST_EQ(storage_nvs_init(), ESP_ERR_NOT_FOUND);
    TEST_EQ(storage_nvs_state(), STORAGE_NVS_FAULT);
    TEST_EQ(erase_calls, 0);
}

static void test_erase_refuses_without_token(void)
{
    reset(ESP_ERR_NVS_NO_FREE_PAGES, ESP_OK);
    storage_nvs_init();
    init_calls = 0;
    TEST_EQ(storage_nvs_erase(0), ESP_ERR_INVALID_ARG);
    TEST_EQ(storage_nvs_erase(0x57495045u), ESP_ERR_INVALID_ARG);   /* SDM_CONFIRM_WIPE: another token */
    TEST_EQ(storage_nvs_erase(STORAGE_CONFIRM_ERASE ^ 1), ESP_ERR_INVALID_ARG);
    TEST_EQ(erase_calls, 0);
    TEST_EQ(init_calls, 0);
    TEST_EQ(storage_nvs_state(), STORAGE_NVS_NEEDS_ERASE);           /* unchanged */
}

static void test_erase_with_token(void)
{
    reset(ESP_ERR_NVS_NEW_VERSION_FOUND, ESP_OK);
    storage_nvs_init();
    TEST_EQ(storage_nvs_erase(STORAGE_CONFIRM_ERASE), ESP_OK);
    TEST_EQ(erase_calls, 1);
    TEST_EQ(init_calls, 2);              /* initialised again after the erase */
    TEST_EQ(storage_nvs_state(), STORAGE_NVS_READY);
}

static void test_erase_failure_reported(void)
{
    reset(ESP_ERR_NVS_NO_FREE_PAGES, ESP_OK);
    storage_nvs_init();
    erase_ret = ESP_FAIL;
    TEST_EQ(storage_nvs_erase(STORAGE_CONFIRM_ERASE), ESP_FAIL);
    TEST_EQ(init_calls, 1);              /* no init on a failed erase */
    TEST_EQ(storage_nvs_state(), STORAGE_NVS_FAULT);
}

static void test_init_after_erase_still_failing(void)
{
    reset(ESP_ERR_NVS_NO_FREE_PAGES, ESP_ERR_NVS_NO_FREE_PAGES);
    storage_nvs_init();
    TEST_EQ(storage_nvs_erase(STORAGE_CONFIRM_ERASE), ESP_ERR_NVS_NO_FREE_PAGES);
    TEST_EQ(erase_calls, 1);             /* exactly one erase, never a loop */
    TEST_EQ(storage_nvs_state(), STORAGE_NVS_NEEDS_ERASE);
}

static void test_state_str(void)
{
    TEST_TRUE(strcmp(storage_nvs_state_str(STORAGE_NVS_UNINIT), "not initialised") == 0);
    TEST_TRUE(strcmp(storage_nvs_state_str(STORAGE_NVS_READY), "ready") == 0);
    TEST_TRUE(strcmp(storage_nvs_state_str(STORAGE_NVS_NEEDS_ERASE), "unreadable, needs erase") == 0);
    TEST_TRUE(strcmp(storage_nvs_state_str(STORAGE_NVS_FAULT), "fault") == 0);
    TEST_TRUE(strcmp(storage_nvs_state_str((storage_nvs_state_t)99), "?") == 0);
}

int main(void)
{
    SUITE("test_storage_nvs");
    test_state_before_init();
    test_init_ok();
    test_init_no_free_pages_does_not_erase();
    test_init_new_version_does_not_erase();
    test_init_other_error_is_fault();
    test_erase_refuses_without_token();
    test_erase_with_token();
    test_erase_failure_reported();
    test_init_after_erase_still_failing();
    test_state_str();
    TALLY("test_storage_nvs");
}
