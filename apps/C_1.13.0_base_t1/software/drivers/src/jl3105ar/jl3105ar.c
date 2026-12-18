/*
 * Copyright (c) 2024 HPMicro
 *
 * SPDX-License-Identifier: BSD-3-Clause
 *
 */

/*---------------------------------------------------------------------
 * Includes
 *---------------------------------------------------------------------
 */
#include "jl3105ar_regs.h"
#include "jl3105ar.h"
/*---------------------------------------------------------------------
 * Internal API
 *---------------------------------------------------------------------
 */
static void jl3105ar_read(ESC_Type *ptr, uint8_t addr, uint8_t devad, uint16_t reg, uint16_t *data)
{
    esc_mdio_write(ptr, addr, 0x0D, devad);
    esc_mdio_write(ptr, addr, 0x0E, reg);
    esc_mdio_write(ptr, addr, 0x0D, 0x4000 | devad);
    esc_mdio_read(ptr, addr, 0x0E, data);
}

static void jl3105ar_write(ESC_Type *ptr, uint8_t addr, uint8_t devad, uint16_t reg, uint16_t data)
{
    esc_mdio_write(ptr, addr, 0x0D, devad);
    esc_mdio_write(ptr, addr, 0x0E, reg);
    esc_mdio_write(ptr, addr, 0x0D, 0x4000 | devad);
    esc_mdio_write(ptr, addr, 0x0E, data);
}

static bool jl3105ar_check_id(ESC_Type *ptr, uint8_t addr)
{
    uint16_t id1, id2;

    jl3105ar_read(ptr, addr, 1, JL3105AR_PHYID1, &id1);
    jl3105ar_read(ptr, addr, 1, JL3105AR_PHYID2, &id2);

    if (JL3105AR_PHYID1_OUI_MSB_GET(id1) == JL3105AR_ID1 && JL3105AR_PHYID2_OUI_LSB_GET(id2) == JL3105AR_ID2) {
        return true;
    } else {
        return false;
    }
}

/*---------------------------------------------------------------------
 * API
 *---------------------------------------------------------------------
 */
void jl3105ar_reset(ESC_Type *ptr, uint8_t addr)
{
    uint16_t data;

    jl3105ar_read(ptr, addr, 3, 0x8000, &data);
    data |= 0x8000;
    jl3105ar_write(ptr, addr, 3, 0x8000, data);
}

void jl3105ar_basic_mode_default_config(ESC_Type *ptr, jl3105ar_config_t *config)
{
    (void)ptr;
}

hpm_stat_t jl3105ar_phy_config_led_mode(ESC_Type *ptr, uint8_t addr)
{
    hpm_stat_t stat;
    uint16_t data;

    jl3105ar_read(ptr, addr, 3, 0x8001, &data);
    data &= ~0x0f00;
    data |= 0x0200;
    jl3105ar_write(ptr, addr, 3, 0x8001, data);

    return status_success;
}

bool jl3105ar_basic_mode_init(ESC_Type *ptr, jl3105ar_config_t *config)
{
    /* check the id of jl3105ar */
    if (jl3105ar_check_id(ptr, JL3105AR_ADDR) == false) {
        return false;
    }

    if (jl3105ar_check_id(ptr, JL3105AR_ADDR2) == false) {
        return false;
    }

    jl3105ar_set_master(ptr, JL3105AR_ADDR2);
    jl3105ar_set_slave(ptr, JL3105AR_ADDR);

    return true;
}

void jl3105ar_set_master(ESC_Type *ptr, uint8_t addr)
{
    uint16_t data;

    jl3105ar_read(ptr, addr, 1, 0x834, &data);
    data |= 0x4000;
    jl3105ar_write(ptr, addr, 1, 0x834, data);
}

void jl3105ar_set_slave(ESC_Type *ptr, uint8_t addr)
{
    uint16_t data;

    jl3105ar_read(ptr, addr, 1, 0x834, &data);
    data &= ~0x4000;
    jl3105ar_write(ptr, addr, 1, 0x834, data);
}
