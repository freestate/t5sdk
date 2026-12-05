/*
 * SPDX-FileCopyrightText: 2026 Akisa
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 */
/* Minimal esp_attr.h stub: attribute macros are no-ops on the host (the target
   places code/data in IRAM/DRAM; on the host everything is plain). */
#pragma once

#define IRAM_ATTR
#define DRAM_ATTR
#define FLASH_RO_ATTR
#define ROM_FUNC
#define SOC_CPU_CORES 2
