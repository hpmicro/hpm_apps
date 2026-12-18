/*
 * Copyright (c) 2024 HPMicro
 *
 * SPDX-License-Identifier: BSD-3-Clause
 *
 */

#include "hpm_ecat_phy.h"
#include "hpm_gpio_drv.h"

void ecat_phy_reset(void)
{
#if (BOARD_ANY_PORT_USE_T1)
    /* T1 PHYs (JL3105AR/YT8010A) share reset pin */
    gpio_write_pin(BOARD_ECAT_T1_PHY0_RESET_GPIO, BOARD_ECAT_T1_PHY0_RESET_GPIO_PORT_INDEX, BOARD_ECAT_T1_PHY0_RESET_PIN_INDEX, JL3105AR_RESET_LEVEL);
    board_delay_ms(JL3105AR_RESET_HOLD_TIME_MS);
    gpio_write_pin(BOARD_ECAT_T1_PHY0_RESET_GPIO, BOARD_ECAT_T1_PHY0_RESET_GPIO_PORT_INDEX, BOARD_ECAT_T1_PHY0_RESET_PIN_INDEX, !JL3105AR_RESET_LEVEL);
    board_delay_ms(JL3105AR_RESET_WAIT_TIME_MS);
#endif
#if (BOARD_ANY_PORT_NOT_USE_T1)
    gpio_write_pin(BOARD_ECAT_PHY0_RESET_GPIO, BOARD_ECAT_PHY0_RESET_GPIO_PORT_INDEX, BOARD_ECAT_PHY0_RESET_PIN_INDEX, JL11X1_RESET_LEVEL);
    board_delay_ms(JL11X1_RESET_HOLD_TIME_MS);
    gpio_write_pin(BOARD_ECAT_PHY0_RESET_GPIO, BOARD_ECAT_PHY0_RESET_GPIO_PORT_INDEX, BOARD_ECAT_PHY0_RESET_PIN_INDEX, !JL11X1_RESET_LEVEL);
    board_delay_ms(JL11X1_RESET_WAIT_TIME_MS);
#endif
    return;
}

void ecat_phy_keep_reset(void)
{
#if (BOARD_ANY_PORT_USE_T1)
    /* T1 PHYs (JL3105AR/YT8010A) share reset pin */
    gpio_write_pin(BOARD_ECAT_T1_PHY0_RESET_GPIO, BOARD_ECAT_T1_PHY0_RESET_GPIO_PORT_INDEX, BOARD_ECAT_T1_PHY0_RESET_PIN_INDEX, JL3105AR_RESET_LEVEL);
    board_delay_ms(JL3105AR_RESET_HOLD_TIME_MS);
#endif

#if (BOARD_ANY_PORT_NOT_USE_T1)
    gpio_write_pin(BOARD_ECAT_PHY0_RESET_GPIO, BOARD_ECAT_PHY0_RESET_GPIO_PORT_INDEX, BOARD_ECAT_PHY0_RESET_PIN_INDEX, JL11X1_RESET_LEVEL);
    board_delay_ms(JL11X1_RESET_HOLD_TIME_MS);
#endif
    return;
}

/* config PHY LED mode (JL1111 Page 7 Register 19, bits[5:4] to 0) */
static hpm_stat_t ecat_jl1111_phy_config(ESC_Type *ptr, uint8_t phy_addr)
{
    hpm_stat_t stat;

    stat = esc_mdio_write(ptr, phy_addr, JL11X1_PAGESEL_REG_OFFSET, JL11X1_WOLEN_REG_OFFSET / 32);
    if (stat != status_success) {
        return stat;
    }

    stat = esc_mdio_write(ptr, phy_addr, JL11X1_WOLEN_REG_OFFSET % 32, JL11X1_WOLEN_REG_VALUE);
    if (stat != status_success) {
        return stat;
    }

    stat = esc_mdio_write(ptr, phy_addr, JL11X1_PAGESEL_REG_OFFSET, 0);
    if (stat != status_success) {
        return stat;
    }

    return status_success;
}

hpm_stat_t ecat_phy_config(ESC_Type *ptr)
{
    hpm_stat_t stat;

    /* PORT0 */
#if BOARD_PORT0_USE_T1
    sel_t1_smi_pins();
    stat = jl3105ar_phy_config_led_mode(ptr, /*BOARD_ECAT_T1_PHY0_ADDR*/0);
    jl3105ar_reset(ptr,0);
#else
    sel_tx_smi_pins();
    stat = ecat_jl1111_phy_config(ptr, /*BOARD_ECAT_PHY0_ADDR*/0);
#endif
    if (stat != status_success) {
        return stat;
    }

    /* PORT1 */
#if BOARD_ECAT_SUPPORT_PORT1
#if BOARD_PORT1_USE_T1
    sel_t1_smi_pins();
    stat = jl3105ar_phy_config_led_mode(ptr, /*BOARD_ECAT_T1_PHY1_ADDR*/2);
    jl3105ar_reset(ptr,2);
#else
    sel_tx_smi_pins();
    stat = ecat_jl1111_phy_config(ptr, /*BOARD_ECAT_PHY1_ADDR*/1);
#endif
    if (stat != status_success) {
        return stat;
    }
#endif

    /* PORT2 */
#if BOARD_ECAT_SUPPORT_PORT2
#if BOARD_PORT2_USE_T1
    sel_t1_smi_pins();
    yt8010a_int_init(ptr, 0);
    stat = yt8010a_phy_config(ptr, /*BOARD_ECAT_T1_PHY2_ADDR*/1);
#else
    sel_tx_smi_pins();
    stat = ecat_jl1111_phy_config(ptr, /*BOARD_ECAT_PHY2_ADDR*/2);
#endif
    if (stat != status_success) {
        return stat;
    }
#endif

    return status_success;
}
