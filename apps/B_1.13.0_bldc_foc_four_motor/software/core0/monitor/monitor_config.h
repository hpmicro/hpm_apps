/*
 * Copyright (c) 2026 HPMicro
 *
 * SPDX-License-Identifier: BSD-3-Clause
 *
 * HPM Monitor configuration for the four-axis EtherCAT application; 四轴 EtherCAT 应用的 HPM Monitor 配置。
 */

#ifndef FOUR_MOTOR_MONITOR_CONFIG_H
#define FOUR_MOTOR_MONITOR_CONFIG_H

#include "board.h"

/**
 * @brief HPM Monitor device identity.
 *        ;HPM Monitor 设备标识。
 */
#define MONITOR_PID                         (0xFFFFU)
#define MONITOR_VID                         (0x34B7U)

/**
 * @brief Monitor protocol/profile memory limits.
 *        ;Monitor 协议和配置文件内存限制。
 */
#define MONITOR_PROFILE_MAXSIZE             (4096U)
#define MONITOR_MEM_SIZE                     (40U * 1024U)

/**
 * @brief Disable Monitor-internal console output.
 *        ;关闭 Monitor 内部串口输出。
 */
#define CONFIG_MONITOR_DBG_LEVEL            (0)
#define CONFIG_MONITOR_PRINTF(...)          do { } while (0)

/**
 * @brief Monitor communication runs on Core0.
 *        ;Monitor 通信运行在 Core0。
 */
#define CONFIG_MONITOR_RUNNING_CORE         HPM_CORE0

/**
 * @brief Non-cacheable and aligned buffers used by Monitor.
 *        ;Monitor 使用的非缓存对齐缓冲区。
 */
#define MONITOR_NOCACHE_RAM_SECTION         __attribute__((section(".noncacheable")))
#define MONITOR_NOCACHE_AHB_SECTION         __attribute__((section(".ahb_sram")))
#define MONITOR_ATTR_ALIGN(alignment)        ATTR_ALIGN(alignment)

#if defined(CONFIG_USB_CHANNEL) && CONFIG_USB_CHANNEL
/**
 * @brief Poll USB from monitor_handle() to avoid USB interrupts.
 *        ;在 monitor_handle() 中轮询 USB，避免 USB 中断。
 */
/* SDK apps Monitor USB port calls this before its definition. ;SDK 的 Monitor USB 端口在定义前需要此声明。 */
void monitor_usb_tx_poll(void);
#define CONFIG_USB_POLLING_ENABLE
#define MONITOR_USB_BASE                    CONFIG_HPM_USBD_BASE
#define MONITOR_USB_BUSID                   (0U)
#define MONITOR_USB_IRQ                     CONFIG_HPM_USBD_IRQn
#define MONITOR_USB_PRIORITY                (2U)
#endif

#if defined(CONFIG_UART_CHANNEL) && CONFIG_UART_CHANNEL
/**
 * @brief UART transport uses the board console UART.
 *        ;UART 通信使用板级控制台 UART。
 */
#define MONITOR_UART_BASE                   BOARD_CONSOLE_UART_BASE
#define MONITOR_UART_CLK_NAME               BOARD_CONSOLE_UART_CLK_NAME
#define MONITOR_UART_IRQ                    BOARD_CONSOLE_UART_IRQ
#define MONITOR_UART_BAUDRATE               BOARD_CONSOLE_UART_BAUDRATE
#define MONITOR_UART_DMA_CONTROLLER         HPM_HDMA
#define MONITOR_UART_DMAMUX_CONTROLLER      HPM_DMAMUX
#define MONITOR_UART_TX_DMA_CHN             (0U)
#define MONITOR_UART_RX_DMA_CHN             (1U)
#define MONITOR_UART_TX_DMA_REQ             BOARD_CONSOLE_UART_TX_DMA_REQ
#define MONITOR_UART_RX_DMA_REQ             BOARD_CONSOLE_UART_RX_DMA_REQ
#define MONITOR_UART_TX_DMAMUX_CHN          DMA_SOC_CHN_TO_DMAMUX_CHN(MONITOR_UART_DMA_CONTROLLER, MONITOR_UART_TX_DMA_CHN)
#define MONITOR_UART_RX_DMAMUX_CHN          DMA_SOC_CHN_TO_DMAMUX_CHN(MONITOR_UART_DMA_CONTROLLER, MONITOR_UART_RX_DMA_CHN)
#define MONITOR_UART_DMA_IRQ                IRQn_HDMA
#endif

/**
 * @brief Monitor reporting resource limits.
 *        ;Monitor 上报资源限制。
 */
#define MONITOR_REPORT_MAXCOUNT             (16U)
#define MONITOR_STREAM_BUFFER_MAXCOUNT      MONITOR_REPORT_MAXCOUNT
#define MONITOR_CHANNEL_MAXCOUNT            (64U) /* Registry includes built-in constructors; independent of active reports. ;注册表容量包含内建构造函数，与当前启用的报告项数量独立。 */
#define MONITOR_TRIGGER_MAXCOUNT            (16U)
#define MONITOR_DATA_LIST_MAXCOUNT          (20U)

#define MONITOR_SAMPLE_GPTMR_1_BASE         HPM_GPTMR0
#define MONITOR_SAMPLE_GPTMR_1_IRQ          IRQn_GPTMR0
#define MONITOR_SAMPLE_GPTMR_1_CLOCK        clock_gptmr0
#define MONITOR_SAMPLE_GPTMR_2_BASE         HPM_GPTMR1
#define MONITOR_SAMPLE_GPTMR_2_IRQ          IRQn_GPTMR1
#define MONITOR_SAMPLE_GPTMR_2_CLOCK        clock_gptmr1
#define MONITOR_SAMPLE_GPTMR_3_BASE         HPM_GPTMR2
#define MONITOR_SAMPLE_GPTMR_3_IRQ          IRQn_GPTMR2
#define MONITOR_SAMPLE_GPTMR_3_CLOCK        clock_gptmr2
#define MONITOR_SAMPLE_GPTMR_4_BASE         HPM_GPTMR3
#define MONITOR_SAMPLE_GPTMR_4_IRQ          IRQn_GPTMR3
#define MONITOR_SAMPLE_GPTMR_4_CLOCK        clock_gptmr3

#ifdef HPM_XDMA
#define MONITOR_SAMPLE_DMA_1_BASE           HPM_XDMA_BASE
#define MONITOR_SAMPLE_DMA_1                HPM_XDMA
#else
#define MONITOR_SAMPLE_DMA_1_BASE           HPM_HDMA_BASE
#define MONITOR_SAMPLE_DMA_1                HPM_HDMA
#endif
#define MONITOR_SAMPLE_DMAMUX_BASE          HPM_DMAMUX

#endif /* FOUR_MOTOR_MONITOR_CONFIG_H */
