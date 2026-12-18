/*
 * Copyright (c) 2021 HPMicro
 *
 * SPDX-License-Identifier: BSD-3-Clause
 *
 * Emits the application firmware header (.app_fw_header) at the very start of
 * the flash_xip image. The bootuser reads this header (magic / version / hash)
 * to validate and select the bank before jumping.
 */
#include "hpm_appheader.h"

__attribute__ ((section(".app_fw_header"))) const hpm_app_header_t app_head = {
    HPM_APP_FILE_FLAG_MAGIC,
    0,
    0,
    0,
    0x22,
    0,
    0,
    0,
    0,
    0,
    {0},
};


