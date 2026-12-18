/*
 * Copyright (c) 2024 HPMicro
 * SPDX-License-Identifier: BSD-3-Clause
 *
 * bootuser for bldc_foc_four_motor_dualcore_opt (HPM6E80)
 *
 * Upgrade-activation flow (mirrors hpm5e_ecat_stepper2.0/software/bootuser):
 *   1. ROM boots from the header at 0x1000 and runs this code at 0x3000.
 *   2. Initialise the board + XPI NOR flash.
 *   3. Pick the newest valid APP bank (APP1 / APP2) via magic/version/hash.
 *   4. hpm_appindex_jump() to the chosen bank.
 *
 * When no valid application is present, the bootuser starts the EtherCAT
 * FoE service itself.  This permits factory provisioning with only bootuser
 * in flash: the first signed application is downloaded in Bootstrap state.
 */

#include "board.h"
#include "hpm_platform.h"
#include "hpm_flashmap.h"
#include "hpm_ota.h"
#include "hpm_gpio_drv.h"
#include "hpm_appheader.h"
#include "ecat_foe.h"
#include "boot_user.h"

#ifndef BIT
#define BIT(n) (1UL << (n))
#endif

/**
 * @brief Check the PBUT/user button; held at power-on forces upgrade mode.
 */
bool bootuser_check_pbutn_bootmode(void)
{
#ifdef BOARD_APP_GPIO_CTRL
    uint32_t count = 0;
    gpio_set_pin_input(BOARD_APP_GPIO_CTRL, BOARD_APP_GPIO_INDEX, BOARD_APP_GPIO_PIN);
    for (uint8_t i = 0; i < 10; i++) {
        if (BOARD_BUTTON_PRESSED_VALUE == gpio_read_pin(BOARD_APP_GPIO_CTRL,
                                                         BOARD_APP_GPIO_INDEX,
                                                         BOARD_APP_GPIO_PIN)) {
            count++;
        }
        board_delay_ms(10);
    }
    if (count > 9) {
        return true;
    }
#endif
    return false;
}

/**
 * @brief Hash-verify a firmware bank.
 */
static bool bootuser_verify_app_valid(uint32_t addr, hpm_app_header_t *header)
{
    if (header == NULL) {
        return false;
    }
    if (header->hash_enable && header->pwr_hash) {
        if (hpm_ota_package_verify(addr + sizeof(hpm_app_header_t) + FLASH_ADDR_BASE,
                                   header->len, header)) {
            printf("APP%d, verify SUCCESS!\r\n", (addr == FLASH_USER_APP1_ADDR) ? 0 : 1);
            return true;
        }
    } else {
        return true;
    }
    printf("APP%d, valify FAIL!\r\n", (addr == FLASH_USER_APP1_ADDR) ? 0 : 1);
    return false;
}

/**
 * @brief Choose which firmware bank to run.
 */
int bootuser_check_jump_app(bool pbutn_enable)
{
    uint8_t bit = 0;
    hpm_app_header_t *app1_header = NULL;
    hpm_app_header_t *app2_header = NULL;

    if (pbutn_enable && bootuser_check_pbutn_bootmode()) {
        printf("pbut press!\r\n");
        return -1;
    }
    app1_header = hpm_ota_get_flash_header_info(HPM_APP1);
    app2_header = hpm_ota_get_flash_header_info(HPM_APP2);
    if (app1_header != NULL && app1_header->magic == HPM_APP_FILE_FLAG_MAGIC) {
        bit |= BIT(0);
    }
    if (app2_header != NULL && app2_header->magic == HPM_APP_FILE_FLAG_MAGIC) {
        bit |= BIT(1);
    }
    if (bit == 3) {
        printf("ver1:%d,ver2:%d\r\n", app1_header->version, app2_header->version);
        if (app1_header->version >= app2_header->version) {
            if (bootuser_verify_app_valid(FLASH_USER_APP1_ADDR, app1_header)) {
                return HPM_APP1;
            }
        }
#ifdef FLASH_USER_APP2_ADDR
        if (bootuser_verify_app_valid(FLASH_USER_APP2_ADDR, app2_header)) {
            return HPM_APP2;
        }
#endif
        if (bootuser_verify_app_valid(FLASH_USER_APP1_ADDR, app1_header)) {
            return HPM_APP1;
        }
    } else if (bit == 2) {
#ifdef FLASH_USER_APP2_ADDR
        if (bootuser_verify_app_valid(FLASH_USER_APP2_ADDR, app2_header)) {
            return HPM_APP2;
        }
#endif
    } else if (bit == 1) {
        if (bootuser_verify_app_valid(FLASH_USER_APP1_ADDR, app1_header)) {
            return HPM_APP1;
        }
    }
    return -1;
}

int main(void)
{
    int ret = 0;
    int boot_index = 0;

    /* BSP initialisation */
    board_init();
    board_init_gpio_pins();

    printf("bootuser: bldc_foc_four_motor_dualcore!!\r\n");

    /* Platform flash initialisation */
    ret = hpm_platform_flash_init();
    if (ret != 0) {
        printf("BAD! flash init fail:%d\r\n", ret);
        while (1) {
        }
    }

    /* Calculate the firmware area to be jumped */
    boot_index = bootuser_check_jump_app(false);
    printf("APP index:%d\r\n", boot_index);
    if (boot_index >= 0) {
        /* hpm app jump */
        hpm_appindex_jump((uint8_t)boot_index);
    }

    /* No valid APP: use the same SSC/FoE Bootstrap service as the reference
     * bootuser.  A successfully received, verified update requests a reset;
     * the next boot selects and jumps to the newly programmed APP1 slot. */
    printf("bootuser: no valid app, starting EtherCAT FoE recovery\r\n");
    (void)hpm_ecat_foe_task();

    /* The FoE task normally never returns. Keep a safe fallback in case ESC
     * initialisation fails so that the bootuser remains recoverable by J-Link. */
    while (1) {
    }
    return 0;
}


