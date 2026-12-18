/*
 * Copyright (c) 2024 HPMicro
 *
 * SPDX-License-Identifier: BSD-3-Clause
 *
 */

#include "yt8010a.h"
#include "board.h"
#include "hpm_gpio_drv.h"

static void yt8010a_EX_read(ESC_Type *ptr, uint8_t phy_addr, uint16_t reg_addr, uint16_t *data)
{
    esc_mdio_write(ptr, phy_addr, YT8010A_DRAO, reg_addr);
    esc_mdio_read(ptr, phy_addr, YT8010A_DRDA, data);
}

static void yt8010a_EX_write(ESC_Type *ptr, uint8_t phy_addr, uint16_t reg_addr, uint16_t data)
{
    esc_mdio_write(ptr, phy_addr, YT8010A_DRAO, reg_addr);
    esc_mdio_write(ptr, phy_addr, YT8010A_DRDA, data);
}

hpm_stat_t yt8010a_phy_config(ESC_Type *ptr, uint8_t addr)
{
    hpm_stat_t stat;
    uint16_t data;

    yt8010a_EX_read(ptr, addr, YT8010A_EX_PC, &data);
    data |= 0x4000; /* pad sel int */
    yt8010a_EX_write(ptr, addr, YT8010A_EX_PC, data);

    /* enable link_success (bit 10) and link_loss (bit 11) interrupt masks */
    stat = esc_mdio_write(ptr, addr, YT8010A_IMR, 0xC00);
    if (stat != status_success) {
        return stat;
    }

    /* clear any pending interrupt by reading status */
    stat = esc_mdio_read(ptr, addr, YT8010A_ISR, &data);
    if (stat != status_success) {
        return stat;
    }

    return status_success;
}

void yt8010a_int_init(ESC_Type *ptr, uint8_t phy_addr)
{
    (void)phy_addr;

    /* init NMII_LINK2 to link_down */
    ptr->GPR_CFG2 |=ESC_GPR_CFG2_NMII_LINK2_GPR_MASK;

    /* configure PE05 GPIO falling edge interrupt */

    gpio_set_pin_input(BOARD_YT8010A_INT_GPIO_CTRL, BOARD_YT8010A_INT_GPIO_INDEX, BOARD_YT8010A_INT_GPIO_PIN);

    gpio_config_pin_interrupt(BOARD_YT8010A_INT_GPIO_CTRL, BOARD_YT8010A_INT_GPIO_INDEX, BOARD_YT8010A_INT_GPIO_PIN, gpio_interrupt_trigger_edge_falling);
    gpio_enable_pin_interrupt(BOARD_YT8010A_INT_GPIO_CTRL, BOARD_YT8010A_INT_GPIO_INDEX, BOARD_YT8010A_INT_GPIO_PIN);
    intc_m_enable_irq_with_priority(BOARD_YT8010A_INT_IRQ, 5);
}
