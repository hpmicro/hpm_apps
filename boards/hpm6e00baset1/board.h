/*
 * Copyright (c) 2024 HPMicro
 *
 * SPDX-License-Identifier: BSD-3-Clause
 *
 */

#ifndef _HPM_BOARD_H
#define _HPM_BOARD_H
#include <stdio.h>
#include "hpm_common.h"
#include "hpm_clock_drv.h"
#include "hpm_soc.h"
#include "hpm_soc_feature.h"
#include "pinmux.h"
#if !defined(CONFIG_NDEBUG_CONSOLE) || !CONFIG_NDEBUG_CONSOLE
#include "hpm_debug_console.h"
#endif

#define BOARD_NAME          "hpm6e00_base_t1"
#define BOARD_UF2_SIGNATURE (0x0A4D5048UL)
#define BOARD_CPU_FREQ      (600000000UL)

#define SEC_CORE_IMG_START CORE1_ILM_LOCAL_BASE

#ifndef BOARD_RUNNING_CORE
#define BOARD_RUNNING_CORE HPM_CORE0
#endif

#if !defined(CONFIG_NDEBUG_CONSOLE) || !CONFIG_NDEBUG_CONSOLE
#ifndef BOARD_CONSOLE_TYPE
#define BOARD_CONSOLE_TYPE CONSOLE_TYPE_UART
#endif

#if BOARD_CONSOLE_TYPE == CONSOLE_TYPE_UART
#ifndef BOARD_CONSOLE_UART_BASE
#if BOARD_RUNNING_CORE == HPM_CORE0
#define BOARD_CONSOLE_UART_BASE       HPM_UART0
#define BOARD_CONSOLE_UART_CLK_NAME   clock_uart0
#define BOARD_CONSOLE_UART_IRQ        IRQn_UART0
#define BOARD_CONSOLE_UART_TX_DMA_REQ HPM_DMA_SRC_UART0_TX
#define BOARD_CONSOLE_UART_RX_DMA_REQ HPM_DMA_SRC_UART0_RX
#else
#define BOARD_CONSOLE_UART_BASE       HPM_UART1
#define BOARD_CONSOLE_UART_CLK_NAME   clock_uart1
#define BOARD_CONSOLE_UART_IRQ        IRQn_UART1
#define BOARD_CONSOLE_UART_TX_DMA_REQ HPM_DMA_SRC_UART1_TX
#define BOARD_CONSOLE_UART_RX_DMA_REQ HPM_DMA_SRC_UART1_RX
#endif
#endif
#define BOARD_CONSOLE_UART_BAUDRATE (115200UL)
#endif
#endif

/* rtthread-nano finsh section */
#define BOARD_RT_CONSOLE_BASE BOARD_CONSOLE_UART_BASE

/* nor flash section */
#define BOARD_FLASH_BASE_ADDRESS (0x80000000UL)
#define BOARD_FLASH_SIZE         (128 * SIZE_1MB)

/* Flash section */
#define BOARD_APP_XPI_NOR_XPI_BASE     (HPM_XPI0)
#define BOARD_APP_XPI_NOR_CFG_OPT_HDR  (0xfcf90001U)
#define BOARD_APP_XPI_NOR_CFG_OPT_OPT0 (0x00000005U)
#define BOARD_APP_XPI_NOR_CFG_OPT_OPT1 (0x00001000U)

/*
 * timer for board delay
 */
#define BOARD_CALLBACK_TIMER          (HPM_GPTMR3)
#define BOARD_CALLBACK_TIMER_CH       1
#define BOARD_CALLBACK_TIMER_IRQ      IRQn_GPTMR3
#define BOARD_CALLBACK_TIMER_CLK_NAME (clock_gptmr3)

/* gptmr section */
#define BOARD_GPTMR                   HPM_GPTMR4
#define BOARD_GPTMR_IRQ               IRQn_GPTMR4
#define BOARD_GPTMR_CHANNEL           0
#define BOARD_GPTMR_DMA_SRC           HPM_DMA_SRC_GPTMR4_0
#define BOARD_GPTMR_CLK_NAME          clock_gptmr4
#define BOARD_GPTMR_PWM               HPM_GPTMR4
#define BOARD_GPTMR_PWM_CHANNEL       0
#define BOARD_GPTMR_PWM_DMA_SRC       HPM_DMA_SRC_GPTMR4_0
#define BOARD_GPTMR_PWM_CLK_NAME      clock_gptmr4
#define BOARD_GPTMR_PWM_IRQ           IRQn_GPTMR4
#define BOARD_GPTMR_PWM_SYNC          HPM_GPTMR4
#define BOARD_GPTMR_PWM_SYNC_CHANNEL  3
#define BOARD_GPTMR_PWM_SYNC_CLK_NAME clock_gptmr4

/* LED */
#define BOARD_LED0_GPIO_CTRL    HPM_GPIO0
#define BOARD_LED0_GPIO_INDEX   GPIO_DO_GPIOD
#define BOARD_LED0_GPIO_PIN     0
#define BOARD_LED1_GPIO_CTRL    HPM_GPIO0
#define BOARD_LED1_GPIO_INDEX   GPIO_DO_GPIOD
#define BOARD_LED1_GPIO_PIN     1
#define BOARD_LED0_CTRL_INDEX   0
#define BOARD_LED1_CTRL_INDEX   1
#define BOARD_LED_CTRL_FLAG_OFF 0
#define BOARD_LED_CTRL_FLAG_ON  1
#define BOARD_LED_CTRL_FLAG_TOG 2

/* KEY */
#define BOARD_KEYA_GPIO_CTRL  HPM_GPIO0
#define BOARD_KEYA_GPIO_INDEX GPIO_DI_GPIOD
#define BOARD_KEYA_GPIO_PIN   21

#define BOARD_KEYB_GPIO_CTRL  HPM_GPIO0
#define BOARD_KEYB_GPIO_INDEX GPIO_DI_GPIOD
#define BOARD_KEYB_GPIO_PIN   22

/* YT8010a interrupt */
#define BOARD_YT8010A_INT_GPIO_CTRL  HPM_GPIO0
#define BOARD_YT8010A_INT_GPIO_INDEX GPIO_DI_GPIOE
#define BOARD_YT8010A_INT_GPIO_PIN   5
#define BOARD_YT8010A_INT_IRQ        IRQn_GPIO0_E

/* EtherCAT definitions */
/* ECAT PORT0 must support */
#ifndef BOARD_ECAT_SUPPORT_PORT1
#define BOARD_ECAT_SUPPORT_PORT1 (1)
#endif
#ifndef BOARD_ECAT_SUPPORT_PORT2
#define BOARD_ECAT_SUPPORT_PORT2 (1)
#endif
#ifndef BOARD_PORT0_USE_T1
#define BOARD_PORT0_USE_T1       (1)
#endif
#ifndef BOARD_PORT1_USE_T1
#define BOARD_PORT1_USE_T1       (1)
#endif
#ifndef BOARD_PORT2_USE_T1
#define BOARD_PORT2_USE_T1       (1)
#endif

#define BOARD_ANY_PORT_USE_T1 ((BOARD_PORT0_USE_T1) || (BOARD_ECAT_SUPPORT_PORT1 && BOARD_PORT1_USE_T1) || (BOARD_ECAT_SUPPORT_PORT2 && BOARD_PORT2_USE_T1))
#define BOARD_ANY_PORT_NOT_USE_T1 \
    ((!BOARD_PORT0_USE_T1) || (BOARD_ECAT_SUPPORT_PORT1 && !BOARD_PORT1_USE_T1) || (BOARD_ECAT_SUPPORT_PORT2 && !BOARD_PORT2_USE_T1))

#define BOARD_ECAT_PHY_RESET_LEVEL            (0)
#define BOARD_ECAT_PHY0_RESET_GPIO            HPM_GPIO0
#define BOARD_ECAT_PHY0_RESET_GPIO_PORT_INDEX GPIO_DO_GPIOA
#define BOARD_ECAT_PHY0_RESET_PIN_INDEX       (10)

#define BOARD_ECAT_PHY1_RESET_GPIO            HPM_GPIO0
#define BOARD_ECAT_PHY1_RESET_GPIO_PORT_INDEX GPIO_DO_GPIOA
#define BOARD_ECAT_PHY1_RESET_PIN_INDEX       (10)

#define BOARD_ECAT_PHY2_RESET_GPIO            HPM_GPIO0
#define BOARD_ECAT_PHY2_RESET_GPIO_PORT_INDEX GPIO_DO_GPIOA
#define BOARD_ECAT_PHY2_RESET_PIN_INDEX       (10)

#define BOARD_ECAT_IN1_GPIO            HPM_GPIO0
#define BOARD_ECAT_IN1_GPIO_PORT_INDEX GPIO_DI_GPIOD
#define BOARD_ECAT_IN1_GPIO_PIN_INDEX  (21U)

#define BOARD_ECAT_IN2_GPIO            HPM_GPIO0
#define BOARD_ECAT_IN2_GPIO_PORT_INDEX GPIO_DI_GPIOD
#define BOARD_ECAT_IN2_GPIO_PIN_INDEX  (22U)

#define BOARD_ECAT_OUT1_GPIO            HPM_GPIO0
#define BOARD_ECAT_OUT1_GPIO_PORT_INDEX GPIO_DO_GPIOD
#define BOARD_ECAT_OUT1_GPIO_PIN_INDEX  (0U)

#define BOARD_ECAT_OUT2_GPIO            HPM_GPIO0
#define BOARD_ECAT_OUT2_GPIO_PORT_INDEX GPIO_DO_GPIOD
#define BOARD_ECAT_OUT2_GPIO_PIN_INDEX  (1U)

#define BOARD_ECAT_OUT_ON_LEVEL (0) /* ECAT control LED on level */

#define BOARD_ECAT_NMII_LINK0_CTRL_INDEX 0
#define BOARD_ECAT_NMII_LINK1_CTRL_INDEX 2
#define BOARD_ECAT_NMII_LINK2_CTRL_INDEX 3
#define BOARD_ECAT_LED_RUN_CTRL_INDEX    4
#define BOARD_ECAT_LED_ERROR_CTRL_INDEX  5
#define BOARD_ECAT_ACT0_CTRL_INDEX       6
#define BOARD_ECAT_ACT1_CTRL_INDEX       7
#define BOARD_ECAT_ACT2_CTRL_INDEX       8

#define BOARD_ECAT_FLASH_EMULATE_EEPROM_ADDR (0x200000) /* offset 2M */

#define BOARD_ECAT_PHY_ADDR_OFFSET (1U)

#define BOARD_ECAT_PHY0_ADDR (1)
#define BOARD_ECAT_PHY1_ADDR (2)
#define BOARD_ECAT_PHY2_ADDR (3)

#define BOARD_ECAT_T1_PHY_RESET_LEVEL            (0)
#define BOARD_ECAT_T1_PHY0_RESET_LEVEL           (0)
#define BOARD_ECAT_T1_PHY0_RESET_GPIO            HPM_GPIO0
#define BOARD_ECAT_T1_PHY0_RESET_GPIO_PORT_INDEX GPIO_DO_GPIOC
#define BOARD_ECAT_T1_PHY0_RESET_PIN_INDEX       (19)

#define BOARD_ECAT_T1_PHY1_RESET_LEVEL           (0)
#define BOARD_ECAT_T1_PHY1_RESET_GPIO            HPM_GPIO0
#define BOARD_ECAT_T1_PHY1_RESET_GPIO_PORT_INDEX GPIO_DO_GPIOC
#define BOARD_ECAT_T1_PHY1_RESET_PIN_INDEX       (19)

#define BOARD_ECAT_T1_PHY2_RESET_LEVEL           (0)
#define BOARD_ECAT_T1_PHY2_RESET_GPIO            HPM_GPIO0
#define BOARD_ECAT_T1_PHY2_RESET_GPIO_PORT_INDEX GPIO_DO_GPIOC
#define BOARD_ECAT_T1_PHY2_RESET_PIN_INDEX       (19)

#define BOARD_ECAT_T1_PHY0_ADDR (1)
#define BOARD_ECAT_T1_PHY1_ADDR (3)
#define BOARD_ECAT_T1_PHY2_ADDR (2)

/* USB section */
#define BOARD_USB      HPM_USB0
#define BOARD_USB_IRQn IRQn_USB0
#define BOARD_USB_BASE HPM_USB0_BASE

#ifndef BOARD_SHOW_CLOCK
#define BOARD_SHOW_CLOCK 1
#endif
#ifndef BOARD_SHOW_BANNER
#define BOARD_SHOW_BANNER 1
#endif
#ifndef BOARD_SHOW_CLOCK
#define BOARD_SHOW_CLOCK 1
#endif
#ifndef BOARD_SHOW_BANNER
#define BOARD_SHOW_BANNER 1
#endif

/* FreeRTOS Definitions */
#define BOARD_FREERTOS_TIMER          HPM_GPTMR6
#define BOARD_FREERTOS_TIMER_CHANNEL  1
#define BOARD_FREERTOS_TIMER_IRQ      IRQn_GPTMR6
#define BOARD_FREERTOS_TIMER_CLK_NAME clock_gptmr6

#define BOARD_FREERTOS_LOWPOWER_TIMER          HPM_PTMR
#define BOARD_FREERTOS_LOWPOWER_TIMER_CHANNEL  1
#define BOARD_FREERTOS_LOWPOWER_TIMER_IRQ      IRQn_PTMR
#define BOARD_FREERTOS_LOWPOWER_TIMER_CLK_NAME clock_ptmr

/* Threadx Definitions */
#define BOARD_THREADX_TIMER          HPM_GPTMR6
#define BOARD_THREADX_TIMER_CHANNEL  1
#define BOARD_THREADX_TIMER_IRQ      IRQn_GPTMR6
#define BOARD_THREADX_TIMER_CLK_NAME clock_gptmr6

#define BOARD_THREADX_LOWPOWER_TIMER          HPM_PTMR
#define BOARD_THREADX_LOWPOWER_TIMER_CHANNEL  1
#define BOARD_THREADX_LOWPOWER_TIMER_IRQ      IRQn_PTMR
#define BOARD_THREADX_LOWPOWER_TIMER_CLK_NAME clock_ptmr

#if defined(__cplusplus)
extern "C" {
#endif /* __cplusplus */

typedef void (*board_timer_cb)(void);

void board_init_console(void);
void board_print_clock_freq(void);
void board_init_uart(UART_Type *ptr);
void board_print_banner(void);
void board_ungate_mchtmr_at_lp_mode(void);
void board_init(void);
void board_delay_us(uint32_t us);
void board_delay_ms(uint32_t ms);
void board_timer_create(uint32_t ms, board_timer_cb cb);
void board_control_led(uint8_t index, uint8_t flag);
void board_init_led(void);
void board_init_key(void);
void board_init_pmp(void);
void board_init_clock(void);
uint32_t board_init_uart_clock(UART_Type *ptr);
// void board_tsw_phy_set(uint8_t index, bool flag);
// void board_init_tsw(void);

void board_init_ethercat(ESC_Type *ptr);

#if defined(__cplusplus)
}
#endif /* __cplusplus */
#endif /* _HPM_BOARD_H */
