/*
 * Copyright (c) 2021-2024 hpmicro
 *
 * SPDX-License-Identifier: BSD-3-Clause
 *
 */

#ifndef HPM_YT8010A_REGS_H
#define HPM_YT8010A_REGS_H


typedef enum {
    YT8010A_BMCR                         = 0,   /* 0x0: Basic Mode Control Register */
    YT8010A_BMSR                         = 1,   /* 0x1: Basic Mode Status Register */
    YT8010A_PHYID1                       = 2,   /* 0x2: PHY Identifier Register 1 */
    YT8010A_PHYID2                       = 3,   /* 0x3: PHY Identifier Register 2 */
    YT8010A_ESR                          = 15,  /* 0x0F: Extended Status Register */
    YT8010A_IMR                          = 18,  /* 0x12: Interrupt Mask Register */
    YT8010A_ISR                          = 19,  /* 0x13: Interrupt Status Register */
    YT8010A_IMR2                         = 22,  /* 0x16: Interrupt Mask Register 2 */
    YT8010A_ISR2                         = 23,  /* 0x17: Interrupt Status Register 2 */
    YT8010A_DRAO                         = 30,  /* 0x1E: Debug Register Address Offset */
    YT8010A_DRDA                         = 31,  /* 0x1F: Debug Register Data */

    YT8010A_EX_BAC1                      = 4096,  /* 0x1000: Extended Basic Auto 100 Control 1 */
    YT8010A_EX_BAS1                      = 4099,  /* 0x1003: Extended Basic Auto 100 Status 1 */
    YT8010A_EX_BAS2                      = 4100,  /* 0x1004: Extended Basic Auto 100 Status 2 */
    YT8010A_EX_BAS3                      = 4101,  /* 0x1005: Extended Basic Auto 100 Status 3 */
    YT8010A_EX_BAS4                      = 4102,  /* 0x1006: Extended Basic Auto 100 Status 4 */
    YT8010A_EX_LPC                       = 4103,  /* 0x1007: Extended Auto100 Low Power Control */
    YT8010A_EX_CC                        = 16384, /* 0x4000: Extended Combo Control1*/
    YT8010A_EX_PC                        = 16385, /* 0x4001: Extended Pad Control */
    YT8010A_EX_CDC                       = 16386  /* 0x4002: Extended Clock Delay Control */

} YT8010A_REG_Type;

#endif /* HPM_YT8010A_REGS_H */
