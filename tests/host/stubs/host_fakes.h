/* Host fakes for the one hardware path the tests exercise. Declared here
   (before the stub inline functions that call them) and defined by each
   test. */
#pragma once
#include <stdint.h>
#include "esp_err.h"
extern esp_err_t  fake_i2c_rc;
extern uint8_t    fake_i2c_mem[64];
extern uint8_t    fake_kbd_row;
esp_err_t fake_i2c_write(uint32_t len, const uint8_t *data);
esp_err_t fake_i2c_read(uint8_t reg, uint8_t *out);
