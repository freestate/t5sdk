/*
 * SPDX-FileCopyrightText: 2026 Akisa
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 */
/*
 * One lock for the SDMMC controller, shared by slot 0 (microSD, storage) and
 * slot 1 (ESP32-C6, esp_hosted via net). ESP-IDF's sdmmc_host_init() and its
 * slot counter are not thread-safe, so whoever initialises or releases a slot
 * holds this lock. Transfers themselves are serialised by the IDF driver.
 */
#include "board.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

static SemaphoreHandle_t s_lock;
static StaticSemaphore_t s_lock_buf;
static portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;

bool board_sdmmc_lock(uint32_t timeout_ms)
{
    if (!s_lock) {
        taskENTER_CRITICAL(&s_mux);
        if (!s_lock) {
            s_lock = xSemaphoreCreateMutexStatic(&s_lock_buf);
        }
        taskEXIT_CRITICAL(&s_mux);
    }
    return xSemaphoreTake(s_lock, pdMS_TO_TICKS(timeout_ms)) == pdTRUE;
}

void board_sdmmc_unlock(void)
{
    if (s_lock) {
        xSemaphoreGive(s_lock);
    }
}
