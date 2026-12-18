/*
 * Copyright (c) 2026 HPMicro
 *
 * SPDX-License-Identifier: BSD-3-Clause
 *
 */

#ifndef _HPM_BOARD_H
#define _HPM_BOARD_H
#include <stdio.h>
#include <stdarg.h>
#include "hpm_common.h"
#include "hpm_clock_drv.h"
#include "hpm_soc.h"
#include "hpm_soc_feature.h"
#include "pinmux.h"
#if !defined(CONFIG_NDEBUG_CONSOLE) || !CONFIG_NDEBUG_CONSOLE
#include "hpm_debug_console.h"
#endif

#define BOARD_NAME          "hpm5100_one_control_four_esc"
#define BOARD_UF2_SIGNATURE (0x0A4D5048UL)

#ifndef BOARD_RUNNING_CORE
#define BOARD_RUNNING_CORE HPM_CORE0
#endif

#if !defined(CONFIG_NDEBUG_CONSOLE) || !CONFIG_NDEBUG_CONSOLE
#ifndef BOARD_CONSOLE_TYPE
#define BOARD_CONSOLE_TYPE CONSOLE_TYPE_UART
#endif

#if BOARD_CONSOLE_TYPE == CONSOLE_TYPE_UART
#ifndef BOARD_CONSOLE_UART_BASE
#define BOARD_CONSOLE_UART_BASE       HPM_UART0
#define BOARD_CONSOLE_UART_CLK_NAME   clock_uart0
#define BOARD_CONSOLE_UART_IRQ        IRQn_UART0
#define BOARD_CONSOLE_UART_TX_DMA_REQ HPM_DMA_SRC_UART0_TX
#define BOARD_CONSOLE_UART_RX_DMA_REQ HPM_DMA_SRC_UART0_RX
#endif
#define BOARD_CONSOLE_UART_BAUDRATE (115200UL)
#endif
#endif

/* nor flash section */
#define BOARD_FLASH_BASE_ADDRESS (0x80000000UL) /* Check */
#define BOARD_FLASH_SIZE         (SIZE_1MB)

/* Flash section */
#define BOARD_APP_XPI_NOR_XPI_BASE     (HPM_XPI0)
#define BOARD_APP_XPI_NOR_CFG_OPT_HDR  (0xfcf90002U)
#define BOARD_APP_XPI_NOR_CFG_OPT_OPT0 (0x00000006U)
#define BOARD_APP_XPI_NOR_CFG_OPT_OPT1 (0x00001000U)

/*MOTOR*/
//PWM
#define BOARD_MOTOR1_PWM              HPM_PWM1
#define BOARD_MOTOR1_PWM_IRQ          IRQn_PWM1
#define BOARD_MOTOR2_PWM              HPM_PWM0
#define BOARD_MOTOR2_PWM_IRQ          IRQn_PWM0
#define BOARD_MOTOR3_PWM              HPM_PWM2
#define BOARD_MOTOR3_PWM_IRQ          IRQn_PWM2
#define BOARD_MOTOR4_PWM              HPM_PWM3
#define BOARD_MOTOR4_PWM_IRQ          IRQn_PWM3

#define BOARD_MOTOR_UH_PWM_CMP_INDEX   (0U)
#define BOARD_MOTOR_UL_PWM_CMP_INDEX   (1U)
#define BOARD_MOTOR_VH_PWM_CMP_INDEX   (2U)
#define BOARD_MOTOR_VL_PWM_CMP_INDEX   (3U)
#define BOARD_MOTOR_WH_PWM_CMP_INDEX   (4U)
#define BOARD_MOTOR_WL_PWM_CMP_INDEX   (5U)

#define BOARD_MOROT_HW_EVENT_CMP_INDEX (6U)

#define BOARD_MOTOR1_UH_PWM_OUTPIN   (7U)
#define BOARD_MOTOR1_UL_PWM_OUTPIN   (9U)
#define BOARD_MOTOR1_VH_PWM_OUTPIN   (0U)
#define BOARD_MOTOR1_VL_PWM_OUTPIN   (2U)
#define BOARD_MOTOR1_WH_PWM_OUTPIN   (1U)
#define BOARD_MOTOR1_WL_PWM_OUTPIN   (3U)

#define BOARD_MOTOR2_UH_PWM_OUTPIN   (1U)
#define BOARD_MOTOR2_UL_PWM_OUTPIN   (4U)
#define BOARD_MOTOR2_VH_PWM_OUTPIN   (2U)
#define BOARD_MOTOR2_VL_PWM_OUTPIN   (5U)
#define BOARD_MOTOR2_WH_PWM_OUTPIN   (3U)
#define BOARD_MOTOR2_WL_PWM_OUTPIN   (0U)

#define BOARD_MOTOR3_UH_PWM_OUTPIN   (13U)
#define BOARD_MOTOR3_UL_PWM_OUTPIN   (4U)
#define BOARD_MOTOR3_VH_PWM_OUTPIN   (7U)
#define BOARD_MOTOR3_VL_PWM_OUTPIN   (3U)
#define BOARD_MOTOR3_WH_PWM_OUTPIN   (5U)
#define BOARD_MOTOR3_WL_PWM_OUTPIN   (2U)

#define BOARD_MOTOR4_UH_PWM_OUTPIN   (0U)
#define BOARD_MOTOR4_UL_PWM_OUTPIN   (8U)
#define BOARD_MOTOR4_VH_PWM_OUTPIN   (1U)
#define BOARD_MOTOR4_VL_PWM_OUTPIN   (14U)
#define BOARD_MOTOR4_WH_PWM_OUTPIN   (3U)
#define BOARD_MOTOR4_WL_PWM_OUTPIN   (15U)


//TRG PWM SYNT
#define BOARD_MOTOR_SYNT                    HPM_SYNT
#define BOARD_MOTOR_TRGM                    HPM_TRGM0
#define BOARD_MOTOR1_PWM_SYNT_TRG_INPUT     HPM_TRGM0_INPUT_SRC_SYNT_CH00
#define BOARD_MOTOR2_PWM_SYNT_TRG_INPUT     HPM_TRGM0_INPUT_SRC_SYNT_CH01
#define BOARD_MOTOR3_PWM_SYNT_TRG_INPUT     HPM_TRGM0_INPUT_SRC_SYNT_CH02
#define BOARD_MOTOR4_PWM_SYNT_TRG_INPUT     HPM_TRGM0_INPUT_SRC_SYNT_CH03
#define BOARD_MOTOR1_PWM_SYNT_TRG_OUTPUT    HPM_TRGM0_OUTPUT_SRC_PWM1_RELOAD_SYNC_PULSE
#define BOARD_MOTOR2_PWM_SYNT_TRG_OUTPUT    HPM_TRGM0_OUTPUT_SRC_PWM0_RELOAD_SYNC_PULSE
#define BOARD_MOTOR3_PWM_SYNT_TRG_OUTPUT    HPM_TRGM0_OUTPUT_SRC_PWM2_RELOAD_SYNC_PULSE
#define BOARD_MOTOR4_PWM_SYNT_TRG_OUTPUT    HPM_TRGM0_OUTPUT_SRC_PWM3_RELOAD_SYNC_PULSE

//TRG ADC
#define BOARD_MOTOR_PWM_TRIGGER_ADC_CMP_INDEX       (10U)
#define BOARD_MOTOR_PWM_TRIGGER_ADC_PWM_CH          (10U)

#define BOARD_MOTOR1_PWM_TRIGGER_ADC_PWM             HPM_PWM1
#define BOARD_MOTOR1_PWM_TRIGGER_ADC_TRGM_INPUT      HPM_TRGM0_INPUT_SRC_PWM1_TRIGO_10
#define BOARD_MOTOR1_PWM_TRIGGER_ADC_TRGM_OUTPUT     HPM_TRGM0_OUTPUT_SRC_ADCX_PTRGI0A

#define BOARD_MOTOR2_PWM_TRIGGER_ADC_PWM             HPM_PWM0
#define BOARD_MOTOR2_PWM_TRIGGER_ADC_TRGM_INPUT      HPM_TRGM0_INPUT_SRC_PWM0_TRIGO_10
#define BOARD_MOTOR2_PWM_TRIGGER_ADC_TRGM_OUTPUT     HPM_TRGM0_OUTPUT_SRC_ADCX_PTRGI0B

#define BOARD_MOTOR3_PWM_TRIGGER_ADC_PWM             HPM_PWM2
#define BOARD_MOTOR3_PWM_TRIGGER_ADC_TRGM_INPUT      HPM_TRGM0_INPUT_SRC_PWM2_TRIGO_10
#define BOARD_MOTOR3_PWM_TRIGGER_ADC_TRGM_OUTPUT     HPM_TRGM0_OUTPUT_SRC_ADCX_PTRGI0C

#define BOARD_MOTOR4_PWM_TRIGGER_ADC_PWM             HPM_PWM3
#define BOARD_MOTOR4_PWM_TRIGGER_ADC_TRGM_INPUT      HPM_TRGM0_INPUT_SRC_PWM3_TRIGO_10
#define BOARD_MOTOR4_PWM_TRIGGER_ADC_TRGM_OUTPUT     HPM_TRGM0_OUTPUT_SRC_ADCX_PTRGI1A

//ADC
#define BOARD_MOTOR1_ADC         HPM_ADC0
#define BOARD_MOTOR1_ADC_IRQ     IRQn_ADC0

#define BOARD_MOTOR2_ADC         HPM_ADC1
#define BOARD_MOTOR2_ADC_IRQ     IRQn_ADC1

#define BOARD_MOTOR3_ADC         HPM_ADC2
#define BOARD_MOTOR3_ADC_IRQ     IRQn_ADC2

#define BOARD_MOTOR4_ADC         HPM_ADC3
#define BOARD_MOTOR4_ADC_IRQ     IRQn_ADC3

#define BOARD_MOTOR1_ADC_U_CH    5  //ADC0
#define BOARD_MOTOR1_ADC_V_CH    6  //ADC1
#define BOARD_MOTOR1_ADC_W_CH    1  //ADC2

#define BOARD_MOTOR2_ADC_U_CH    15 //ADC2
#define BOARD_MOTOR2_ADC_V_CH    3  //ADC1
#define BOARD_MOTOR2_ADC_W_CH    4  //ADC0

#define BOARD_MOTOR3_ADC_U_CH    5  //ADC2
#define BOARD_MOTOR3_ADC_V_CH    15 //ADC1
#define BOARD_MOTOR3_ADC_W_CH    1  //ADC0

#define BOARD_MOTOR4_ADC_U_CH    2  //ADC2
#define BOARD_MOTOR4_ADC_V_CH    3  //ADC3
#define BOARD_MOTOR4_ADC_W_CH    2  //ADC0

//OC
#define BOARD_MOTOR_OC_ADC_CH1   6 //ADC3
#define BOARD_MOTOR_OC_ADC_CH2   7 //ADC1

#ifndef BOARD_SHOW_CLOCK
#define BOARD_SHOW_CLOCK 1
#endif
#ifndef BOARD_SHOW_BANNER
#define BOARD_SHOW_BANNER 1
#endif

#if defined(__cplusplus)
extern "C" {
#endif /* __cplusplus */

typedef void (*board_timer_cb)(void);

void board_init(void);
void board_init_console(void);
void board_init_usb_dp_dm_pins(void);
void board_init_clock(void);
void board_delay_us(uint32_t us);
void board_delay_ms(uint32_t ms);
void board_init_pmp(void);
void init_uart_pins(UART_Type *ptr);
uint32_t board_init_adc_clock(void *ptr, bool clk_src_bus);

void board_motor_pins_init(void);

#if defined(__cplusplus)
}
#endif /* __cplusplus */
#endif /* _HPM_BOARD_H */
