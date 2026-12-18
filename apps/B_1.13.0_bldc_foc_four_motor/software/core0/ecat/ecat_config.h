/*
 * Copyright (c) 2024 HPMicro
 *
 * SPDX-License-Identifier: BSD-3-Clause
 *
 */

#ifndef ECAT_CONFIG_H
#define ECAT_CONFIG_H

#include "board.h"
#include "hpm_flashmap.h"

#define FLASH_FILE_SIZE FLASH_USER_APP1_SIZE

/* ecat timer ;EtherCAT 定时器配置。 */
#define ECAT_TIMER_GPTMR        HPM_GPTMR0
#define ECAT_TIMER_GPTMR_CH     (0U)
#define ECAT_TIMER_GPTMR_CLK    (clock_gptmr0)
#define ECAT_TIMER_GPTRM_IRQ    IRQn_GPTMR0

/* ecat flash emulate eeprom function ;Flash 模拟 EtherCAT EEPROM 的功能配置。 */
#define ECAT_EEPROM_FLASH_OFFSET      (FLASH_EEPROM_ADDR)
#define ECAT_EEPROM_FLASH_SECTOR_SIZE (FLASH_SECTOR_SIZE)
#define ECAT_EEPROM_FLASH_SECTOR_CNT  (FLASH_EEPROM_SIZE / FLASH_SECTOR_SIZE)

#define ECAT_INIT_EEPROM_CONTEXT_IN_PROGRAM (0)
//#define ECAT_EEPROM_CHECK_PRODUCT_CODE_AND_REVISION      (1)

/* EEPROM size in bytes, indicate the size of the actual connected eeprom ;实际 EEPROM 容量，单位为字节。 */
#define ECAT_EEPROM_SIZE_BYTE         (16 * 1024)  /* 16K bytes = 128K bits ;16 KiB，即 128 Kibit。 */

/* ecat reset function ;EtherCAT 复位功能配置。 */
#define ECAT_RESET_ESC_PERIPHERAL  0
#define ECAT_RESET_ESC_WITH_MCU    1

#endif /* ECAT_CONFIG_H */