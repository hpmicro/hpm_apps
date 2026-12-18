/*
 * Copyright (c) 2026 HPMicro four-axis FOC project
 * SPDX-License-Identifier: BSD-3-Clause
 *
 * 参考传输层：HPM SDK UART 轮询收发。
 * 这是唯一与具体板卡绑定的文件 —— 换板时只需改本文件的 base/clock 宏，
 * 或整体替换成 UDP / USB CDC，host_bridge.c 与 cia402_four_axis.c 不用动。
 *
 * 注意：不要用 console UART 做桥接，因为它同时承载 printf 日志；
 * 请在 board.h 里挑一路空闲 UART，或把日志重定向到其它口。
 */
#include <string.h>
#include "board.h"
#include "hpm_uart_drv.h"
#include "hpm_clock_drv.h"
#include "host_bridge.h"
#include <FreeRTOS.h>
#include <task.h>

/* 不同 board.h 的 UART 命名不统一，这里按可用性自动挑一路空闲 UART。
 * 现场可在编译命令行用 -DHOST_BRIDGE_UART_BASE=... 精确指定。
 * 注意不要选 console UART（它同时承载 printf 日志）。 */
#ifndef HOST_BRIDGE_UART_BASE
#if defined(BOARD_APP_UART_BASE)
#define HOST_BRIDGE_UART_BASE BOARD_APP_UART_BASE
#elif defined(BOARD_UART1_BASE)
#define HOST_BRIDGE_UART_BASE BOARD_UART1_BASE
#else
#define HOST_BRIDGE_UART_BASE BOARD_CONSOLE_UART_BASE
#endif
#endif
#ifndef HOST_BRIDGE_UART_CLK_NAME
#if defined(BOARD_APP_UART_CLK_NAME)
#define HOST_BRIDGE_UART_CLK_NAME BOARD_APP_UART_CLK_NAME
#elif defined(BOARD_UART1_CLK_NAME)
#define HOST_BRIDGE_UART_CLK_NAME BOARD_UART1_CLK_NAME
#else
#define HOST_BRIDGE_UART_CLK_NAME BOARD_CONSOLE_UART_CLK_NAME
#endif
#endif
#ifndef HOST_BRIDGE_UART_BAUD
#define HOST_BRIDGE_UART_BAUD 921600U
#endif

static int32_t uart_read(uint8_t *buf, uint32_t cap, void *ctx)
{
    (void)ctx;
    uint32_t n = 0;
    while (n < cap) {
        uint8_t byte;
        if (uart_receive_byte(HOST_BRIDGE_UART_BASE, &byte) != status_success) {
            break;
        }
        buf[n++] = byte;
    }
    return (int32_t)n;
}

static int32_t uart_write(const uint8_t *buf, uint32_t len, void *ctx)
{
    (void)ctx;
    for (uint32_t i = 0; i < len; i++) {
        uart_send_byte(HOST_BRIDGE_UART_BASE, buf[i]);
    }
    return (int32_t)len;
}

static uint32_t uart_now_ms(void *ctx)
{
    (void)ctx;
    return (uint32_t)(xTaskGetTickCount() * portTICK_PERIOD_MS);
}

void bridge_uart_init(void)
{
    /* uart_default_config 已经是 8-N-1，不要再手写 parity / stop / word 枚举：
     * 各 SDK 版本枚举名不同（parity_none / word_length_8_bits / stop_bit_1）。 */
    uart_config_t cfg = { 0 };
    uart_default_config(HOST_BRIDGE_UART_BASE, &cfg);
    cfg.src_freq_in_hz = clock_get_frequency(HOST_BRIDGE_UART_CLK_NAME);
    cfg.baudrate = HOST_BRIDGE_UART_BAUD;
    cfg.fifo_enable = true;
    cfg.dma_enable = false;
    (void)uart_init(HOST_BRIDGE_UART_BASE, &cfg);
}

host_bridge_io_t bridge_uart_io(void)
{
    host_bridge_io_t io;
    memset(&io, 0, sizeof(io));
    io.read = uart_read;
    io.write = uart_write;
    io.now_ms = uart_now_ms;
    io.ctx = NULL;
    return io;
}
