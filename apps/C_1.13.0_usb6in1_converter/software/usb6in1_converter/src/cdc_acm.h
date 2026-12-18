/*
 * Copyright (c) 2024 HPMicro
 *
 * SPDX-License-Identifier: BSD-3-Clause
 *
 */

/**
 * @file cdc_acm.h
 * @brief USB CDC buffer ownership and interface registration.
 */
#ifndef _CDC_ACM_H
#define _CDC_ACM_H

#include <stdint.h>
#include <stdbool.h>

struct cdc_line_coding;

#define USB_BUS_ID 0

/* Endpoint addresses */
#define CDC_IN_EP  0x81
#define CDC_OUT_EP 0x02
#define CDC_INT_EP 0x83

/* IN-direction buffers are UART_BUF_SIZE (uart_dma.h) each: uart_handle_rx_data
 * drains the larger RX ring in chunks of that size, so a drain can never
 * overflow a single IN buffer whatever the ring size is. */

/** @brief Return a free CDC IN buffer, or NULL while both buffers are occupied. */
uint8_t *usbd_get_write_buffer_ptr(void);
/** @brief Return the CDC OUT receive buffer. */
uint8_t *usbd_get_read_buffer_ptr(void);
/* Fill the buffer returned by usbd_get_write_buffer_ptr() then submit it:
 * starts the IN transfer immediately, or queues it if one is in flight.
 * (NULL from the getter means both IN buffers are busy -> drop the chunk) */
/** @brief Submit the previously obtained CDC IN buffer containing len bytes. */
void usbd_write_done(uint32_t len);
/** @brief Register the CDC interfaces and endpoints on the selected USB bus. */
void cdc_acm_add_intf(uint8_t busid);
/** @brief Record the initial line settings reported by CDC GET_LINE_CODING. */
void usbd_init_line_coding(struct cdc_line_coding *line_coding);

#endif
