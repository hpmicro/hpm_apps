/**
 * Copyright (c) 2021-2024 HPMicro
 *
 * SPDX-License-Identifier: BSD-3-Clause
 *
 */
#include "global_config.h"

static uint16_t s_u16TimeOutFor10MsCount = 0;
static uint16_t s_u16TimeOutFor100MsCount = 0;
static uint16_t s_u16TimeOutFor1000MsCount = 0;

#define ESC_PORT_MASK ()

static void hpm_a_irq_timer_handler_cb(void)
{
    s_u16TimeOutFor10MsCount++;
    s_u16TimeOutFor100MsCount++;
    s_u16TimeOutFor1000MsCount++;

    if (s_u16TimeOutFor10MsCount >= 10) {
        s_u16TimeOutFor10MsCount = 10;
    }
    if (s_u16TimeOutFor100MsCount >= 100) {
        s_u16TimeOutFor100MsCount = 100;
    }
    if (s_u16TimeOutFor1000MsCount >= 1000) {
        s_u16TimeOutFor1000MsCount = 1000;
    }

}

#if BOARD_PORT2_USE_T1
#include "yt8010a.h"
#include "hpm_gpio_drv.h"

static void yt8010a_phy_isr(void)
{
    uint16_t status;

    sel_t1_smi_pins();
    esc_mdio_read(HPM_ESC, 1, YT8010A_ISR, &status);
    gpio_check_clear_interrupt_flag(BOARD_YT8010A_INT_GPIO_CTRL, BOARD_YT8010A_INT_GPIO_INDEX, BOARD_YT8010A_INT_GPIO_PIN);
    if (status & 0x400) {
        HPM_ESC->GPR_CFG2 &= ~ESC_GPR_CFG2_NMII_LINK2_GPR_MASK;
    } else if (status & 0x800) {
        HPM_ESC->GPR_CFG2 |= ESC_GPR_CFG2_NMII_LINK2_GPR_MASK;
    }
}
SDK_DECLARE_EXT_ISR_M(IRQn_GPIO0_E, yt8010a_phy_isr);
#endif

int main(void)
{
    uint8_t u8Port1Mac[6] = { 0x11, 0x11, 0x11, 0x11, 0x11, 0x11 };
    uint8_t u8Port2Mac[6] = { 0x22, 0x22, 0x22, 0x22, 0x22, 0x22 };
    uint8_t u8Port3Mac[6] = { 0x33, 0x33, 0x33, 0x33, 0x33, 0x33 };
    uint16_t u16Value;
    hpm_stat_t stat;

    board_init();
    board_timer_create(1, hpm_a_irq_timer_handler_cb);
    board_init_ethercat(HPM_ESC);                                            /* init ESC function pins */
    board_init_switch_led();                                                 /* init switch and led for ECAT display */
    HPM_ESC->PHY_CFG0 = ((HPM_ESC->PHY_CFG0 & (~0x1F000000UL)) | (1 << 24)); /* phy addr offset 1 */
    printf("ecat_io\r\n");
    printf("port0 -> %s\n",BOARD_PORT0_USE_T1 ? "T1" : "TX");
    printf("port1 -> %s\n",BOARD_ECAT_SUPPORT_PORT1? BOARD_PORT1_USE_T1 ?"T1" : "TX" : "Not support");
    printf("port2 -> %s\n",BOARD_ECAT_SUPPORT_PORT2? BOARD_PORT2_USE_T1 ?"T1" : "TX" : "Not support");


    /* hardware init */
    stat = ecat_hardware_init(HPM_ESC);
    if (stat != status_success) {
        printf("Init ESC peripheral and related devices(EEPROM/PHY) failed!\n");
        return 0;
    }

    MainInit(); /* SSC Initilize the stack */

#if defined(ESC_EEPROM_EMULATION) && ESC_EEPROM_EMULATION
    pAPPL_EEPROM_Read = ecat_eeprom_emulation_read;
    pAPPL_EEPROM_Write = ecat_eeprom_emulation_write;
    pAPPL_EEPROM_Reload = ecat_eeprom_emulation_reload;
    pAPPL_EEPROM_Store = ecat_eeprom_emulation_store;
#endif

    /* Create basic mapping */
    APPL_GenerateMapping(&nPdInputSize, &nPdOutputSize);

    /* Set stack run flag */
    bRunApplication = TRUE;
    while (bRunApplication == TRUE) {
        MainLoop();

        if (s_u16TimeOutFor10MsCount >= 10) {
            s_u16TimeOutFor10MsCount = 0;
        }

    }
    return 0;
}
