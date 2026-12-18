/**
 * @file cdc_acm.c
 * @brief USB CDC data transfer and UART line configuration.
 */

/*
 * usb6in1_converter CDC ACM application layer
 *
 * Descriptor and USB-stack init are centralized in usb_desc.c / main.c
 * (a composite device has exactly one descriptor set); this file only
 * keeps:
 *   1. USB data buffers (ping-pong read/write_buffer) + line_coding
 *   2. Endpoint callbacks (BULK OUT: PC data -> UART TX DMA ping-pong;
 *      BULK IN: send complete -> free buffer / start the queued one)
 *   3. Interface/endpoint structs (registered by usb6in1_init)
 */

#include <stdio.h>
#include <string.h>
#include "usbd_core.h"
#include "usbd_cdc_acm.h"
#include "cdc_acm.h"
#include "uart_dma.h"
#include "usb_desc.h"
#include "board.h"
#include "hpm_uart_drv.h"

/* USB data buffers live in AHB_SRAM (see TUN_DMA_BUF_ATTR) to keep the nearly
 * full DLM free; access is byte-wise before/after DMA, so no cache concerns. */
TUN_DMA_BUF_ATTR uint8_t read_buffer[UART_BUF_SIZE];
/* Ping-pong IN buffers: while one is being sent by the USB controller the
 * UART task can already fill the other, so a busy IN endpoint no longer
 * forces data to be dropped. uart_handle_rx_data() chunks the (much larger)
 * UART RX ring into UART_BUF_SIZE pieces to fit these buffers. */
TUN_DMA_BUF_ATTR uint8_t write_buffer[2][UART_BUF_SIZE];
static struct cdc_line_coding s_line_coding = {
    .dwDTERate = 115200,
    .bDataBits = 8,
    .bParityType = 0,
    .bCharFormat = 0,
};

/* IN-direction buffer state machine (single writer: uart task / ISR, single
 * reader: USB IN complete callback) */
static uint8_t *buf_free = write_buffer[0]; /* buffer the UART task may fill next */
static uint8_t *buf_ready;    /* filled, waiting for the IN endpoint */
static uint8_t *buf_inflight; /* being sent by the USB controller */
static uint32_t ready_len;
static uint32_t inflight_len;

uint8_t *usbd_get_write_buffer_ptr(void)
{
    return buf_free;
}

void usbd_write_done(uint32_t len)
{
    if (buf_inflight == NULL) {
        /* Endpoint idle: start immediately */
        buf_inflight = buf_free;
        inflight_len = len;
        buf_free = NULL;
        usbd_ep_start_write(USB_BUS_ID, CDC_IN_EP, buf_inflight, len);
    } else {
        /* Endpoint busy: queue the filled buffer, it is sent on completion */
        buf_ready = buf_free;
        ready_len = len;
        buf_free = NULL;
    }
}

uint8_t *usbd_get_read_buffer_ptr(void)
{
    return (uint8_t *)read_buffer;
}

/**
 * @brief OUT endpoint callback (PC -> board, downstream entry)
 *        Appends the packet to the UART TX software ring. The callback must
 *        never wait for UART hardware because it may run in USB ISR context.
 */
void usbd_cdc_acm_bulk_out(uint8_t busid, uint8_t ep, uint32_t nbytes)
{
    if ((nbytes > 0U) && (nbytes <= UART_BUF_SIZE)) {
        (void)uart_tx_enqueue_from_isr(read_buffer, nbytes);
    }
    usbd_ep_start_read(busid, ep, read_buffer, usbd_get_ep_mps(busid, ep));
}

/**
 * @brief IN endpoint callback (board -> PC, send-complete notification)
 *        ZLP detection + release/next-buffer handoff.
 */
void usbd_cdc_acm_bulk_in(uint8_t busid, uint8_t ep, uint32_t nbytes)
{
    if (((nbytes % usbd_get_ep_mps(busid, ep)) == 0) && nbytes) {
        /* Full packet (multiple of MPS) -> must append a ZLP; the current
         * buffer stays in flight until the ZLP completes */
        usbd_ep_start_write(busid, ep, NULL, 0);
    } else {
        /* Transfer done: free the completed buffer, send the queued one */
        if (buf_ready != NULL) {
            buf_free = buf_inflight;
            buf_inflight = buf_ready;
            inflight_len = ready_len;
            buf_ready = NULL;
            usbd_ep_start_write(busid, ep, buf_inflight, inflight_len);
        } else {
            buf_free = buf_inflight;
            buf_inflight = NULL;
        }
    }
}

struct usbd_endpoint cdc_out_ep = {.ep_addr = CDC_OUT_EP, .ep_cb = usbd_cdc_acm_bulk_out};

struct usbd_endpoint cdc_in_ep = {.ep_addr = CDC_IN_EP, .ep_cb = usbd_cdc_acm_bulk_in};

struct usbd_interface intf0;
struct usbd_interface intf1;

/**
 * @brief Register CDC interfaces and endpoints (called by usb6in1_init)
 */
void cdc_acm_add_intf(uint8_t busid)
{
    usbd_add_interface(busid, usbd_cdc_acm_init_intf(busid, &intf0));
    usbd_add_interface(busid, usbd_cdc_acm_init_intf(busid, &intf1));
    usbd_add_endpoint(busid, &cdc_out_ep);
    usbd_add_endpoint(busid, &cdc_in_ep);
}

void usbd_init_line_coding(struct cdc_line_coding *line_coding)
{
    s_line_coding.dwDTERate = line_coding->dwDTERate;
    s_line_coding.bDataBits = line_coding->bDataBits;
    s_line_coding.bParityType = line_coding->bParityType;
    s_line_coding.bCharFormat = line_coding->bCharFormat;
}

void usbd_cdc_acm_set_line_coding(uint8_t busid, uint8_t intf, struct cdc_line_coding *line_coding)
{
    (void)busid;
    (void)intf;

    if ((line_coding->dwDTERate == 0U) ||
        (line_coding->bDataBits < 5U) || (line_coding->bDataBits > 8U) ||
        (line_coding->bParityType > 4U) || (line_coding->bCharFormat > 2U)) {
        return;
    }

    s_line_coding.dwDTERate = line_coding->dwDTERate;
    s_line_coding.bDataBits = line_coding->bDataBits;
    s_line_coding.bParityType = line_coding->bParityType;
    s_line_coding.bCharFormat = line_coding->bCharFormat;
    reinit_board_app_uart(line_coding); /* Reconfigure UART2 with the new parameters */
}

void usbd_cdc_acm_get_line_coding(uint8_t busid, uint8_t intf, struct cdc_line_coding *line_coding)
{
    (void)busid;
    (void)intf;

    line_coding->dwDTERate = s_line_coding.dwDTERate;
    line_coding->bDataBits = s_line_coding.bDataBits;
    line_coding->bParityType = s_line_coding.bParityType;
    line_coding->bCharFormat = s_line_coding.bCharFormat;
}
