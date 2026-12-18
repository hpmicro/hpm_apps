/*
 * Copyright (c) 2024 HPMicro
 *
 * SPDX-License-Identifier: BSD-3-Clause
 *
 */

/**
 * @file uart_dma.h
 * @brief UART bridge initialization, task service and diagnostics API.
 */
#ifndef _UART_DMA_H
#define _UART_DMA_H
#include <stdbool.h>
#include "FreeRTOS.h"
#include "semphr.h"

struct cdc_line_coding;

/* TX software ring, DMA ping-pong buffers, and the generic copy unit */
#define UART_BUF_SIZE    1024
#define UART_TX_RING_SIZE 4096
/* RX ring (UART -> PC). 16KB gives ~65ms of headroom at 2Mbaud; the CDC IN
 * drain is chunked to UART_BUF_SIZE, so a full ring never overflows a single
 * USB buffer. */
#define UART_RX_RING_SIZE 16384

/* UART diagnostics, reported through TUN_ID_SYS / SYS_OP_STATS */
typedef struct {
    uint32_t rx_bytes;      /* bytes forwarded to the host                  */
    uint32_t rx_overrun;    /* bytes lost: DMA wrapped over undrained data  */
    uint32_t rx_stall;      /* drains blocked while the ring was >= 50% full */
    uint32_t rx_high_water; /* worst-case backlog seen in the ring, bytes   */
} uart_stats_t;

extern SemaphoreHandle_t uart_rx_sem;

/** @brief Initialize the bridge UART pins, line settings and receive-idle interrupt. */
void init_board_app_uart(void);
/** @brief Allocate and configure UART RX/TX DMA resources after dma_mgr_init(). */
void init_board_app_dma(void);
/** @brief Forward available UART RX ring data to USB CDC from the UART task. */
void uart_handle_rx_data(void);
/** @brief Submit queued USB-to-UART data from the UART task. */
void uart_handle_tx_data(void);
/**
 * @brief Queue a complete USB packet for UART transmission from ISR context.
 * @param data Packet bytes to copy into the transmit ring.
 * @param len Number of bytes to append.
 * @return true if the complete packet was queued, false for invalid input or insufficient space.
 */
bool uart_tx_enqueue_from_isr(const uint8_t *data, uint32_t len);
/** @brief Return the current UART receive diagnostics counters. */
const uart_stats_t *uart_get_stats(void);
/** @brief Clear the UART receive diagnostics counters. */
void uart_clear_stats(void);
/** @brief Apply host CDC line settings to the bridge UART. */
void reinit_board_app_uart(struct cdc_line_coding *line_coding);

#endif
