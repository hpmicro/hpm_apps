/*
 * Copyright (c) 2021-2024 hpmicro
 *
 * SPDX-License-Identifier: BSD-3-Clause
 *
 */

#ifndef HPM_YT8010A_H
#define HPM_YT8010A_H

#include "hpm_common.h"
#include "hpm_esc_drv.h"
#include "yt8010a_regs.h"


#ifdef __cplusplus
extern "C" {
#endif

hpm_stat_t yt8010a_phy_config(ESC_Type *ptr, uint8_t addr);
void yt8010a_int_init(ESC_Type *ptr, uint8_t phy_addr);

#ifdef __cplusplus
}
#endif

#endif /* HPM_YT8010A_H */
