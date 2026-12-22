/*
 * SPDX-FileCopyrightText: 2026 Akisa
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 */
/*
 * Host stub of board.h: forwards to the real header, so the tests compile against the
 * component's actual API (the hand copy that lived here drifted). Its own includes
 * (esp_err.h, driver/i2c_master.h, driver/gpio.h) resolve to the stubs in this tree.
 */
#pragma once

#include "../../../components/board/include/board.h"
