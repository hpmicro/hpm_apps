/*
 * Copyright (c) 2024 HPMicro
 *
 * SPDX-License-Identifier: BSD-3-Clause
 *
 */

#ifndef HPM_JL3105AR_H
#define HPM_JL3105AR_H

/*---------------------------------------------------------------------
 * Includes
 *---------------------------------------------------------------------
 */
#include "hpm_ecat_phy.h"
#include "hpm_common.h"
#include "jl3105ar_regs.h"

/*---------------------------------------------------------------------
 *  Macro Const Definitions
 *---------------------------------------------------------------------
 */
#ifndef JL3105AR_ADDR
#define JL3105AR_ADDR (2U)
#define JL3105AR_ADDR2 (3U)
#endif

#define JL3105AR_ID1  (0x937CU)
#define JL3105AR_ID2  (0x10U)

/*---------------------------------------------------------------------
 *  Typedef Struct Declarations
 *---------------------------------------------------------------------
 */
typedef struct {
    bool loopback;
    uint8_t speed;
    bool auto_negotiation;
    uint8_t duplex;
} jl3105ar_config_t;

#if defined(__cplusplus)
extern "C" {
#endif /* __cplusplus */
/*---------------------------------------------------------------------
 * Exported Functions
 *---------------------------------------------------------------------
 */
void jl3105ar_reset(ESC_Type *ptr,uint8_t addr);
void jl3105ar_basic_mode_default_config(ESC_Type *ptr, jl3105ar_config_t *config);
bool jl3105ar_basic_mode_init(ESC_Type *ptr, jl3105ar_config_t *config);
hpm_stat_t jl3105ar_phy_config_led_mode(ESC_Type *ptr, uint8_t addr);

#if defined(__cplusplus)
}
#endif /* __cplusplus */
#endif /* HPM_JL3105AR_H */
