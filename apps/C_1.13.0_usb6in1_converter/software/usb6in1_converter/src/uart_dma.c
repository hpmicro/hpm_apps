/*
 * Copyright (c) 2021-2026 HPMicro
 *
 * SPDX-License-Identifier: BSD-3-Clause
 *
 */

/**
 * @file uart_dma.c
 * @brief DMA-backed UART receive and transmit bridge.
 */
/**
 * @file uart_dma.c
 * @brief UART2 side driver - the engine of the USB-to-UART bridge
 *
 * Responsibilities:
 *   1. UART RX: DMA ring buffer (en_infiniteloop) receives in hardware
 *      background; RX-idle IRQ + semaphore wake the task to drain data
 *      (uart_handle_rx_data -> USB).
 *   2. UART TX: USB data -> software ring -> ping-pong DMA buffers -> THR.
 *   3. Baud-rate sync: when the PC changes serial parameters,
 *      reinit_board_app_uart reconfigures UART2.
 *
 * Data flow: external device <=> UART2 RBR/THR <=>(DMA)<=> uart_rx_buf
 *            <=> uart_task <=> USB endpoints
 *
 * usb6in1 adaptation: all DMA goes through dma_mgr (shared with SPI DMA,
 * single IRQ service, avoids a duplicate default_isr_34 definition).
 * HPM5300 uses DMAV2, so the RX ring runs en_infiniteloop (hardware wrap).
 */

#include <stdio.h>
#include <string.h>
#include "board.h"
#include "hpm_clock_drv.h"
#ifdef HPMSOC_HAS_HPMSDK_DMAV2
#include "hpm_dmav2_drv.h"
#else
#include "hpm_dma_drv.h"
#endif
#include "hpm_dma_mgr.h"
#include "hpm_uart_drv.h"
#include "usbd_core.h"
#include "usbd_cdc_acm.h"
#include "cdc_acm.h"
#include "uart_dma.h"
#include "usb_desc.h"
#include "FreeRTOS.h"
#include "task.h"
#include "semphr.h"

#define UART_BASE        BOARD_USB_CDC_ACM_UART
#define UART_CLK_NAME    BOARD_USB_CDC_ACM_UART_CLK_NAME
#define UART_DMA_SRC_RX  BOARD_USB_CDC_ACM_UART_RX_DMA_SRC
#define UART_DMA_SRC_TX  BOARD_USB_CDC_ACM_UART_TX_DMA_SRC

/* DMA buffer must be 4-byte aligned */
ATTR_PLACE_AT_WITH_ALIGNMENT(".ahb_sram", 4) uint8_t uart_rx_buf[UART_RX_RING_SIZE];
static uint32_t rx_front_index;
static uint32_t rx_rear_index;

/* Diagnostics (reported via TUN_ID_SYS / SYS_OP_STATS). Only the uart_task
 * touches these, so no locking is needed for the counters themselves; the
 * SYS reader runs in the GPIO task and only ever reads them. */
static uart_stats_t s_uart_stats;
static uint32_t s_rx_last_rear; /* DMA position at the previous drain */

const uart_stats_t *uart_get_stats(void)
{
    return &s_uart_stats;
}

void uart_clear_stats(void)
{
    s_uart_stats.rx_bytes = 0;
    s_uart_stats.rx_overrun = 0;
    s_uart_stats.rx_stall = 0;
    s_uart_stats.rx_high_water = 0;
}

SemaphoreHandle_t uart_rx_sem;

/* Ping-pong DMA buffers and a single-producer/single-consumer software ring.
 * The USB callback only appends to the ring. uart_task drains it into the DMA
 * buffers, so the USB callback never waits for UART hardware. */
TUN_DMA_BUF_ATTR static uint8_t uart_tx_buf[2][UART_BUF_SIZE];
TUN_DMA_BUF_ATTR static uint8_t uart_tx_ring[UART_TX_RING_SIZE];
static volatile uint32_t tx_ring_head;
static volatile uint32_t tx_ring_tail;
/* Task-side DMA ownership changes are protected against the completion ISR. */
static uint8_t * volatile tx_free = uart_tx_buf[0]; /* next DMA buffer available */
static uint8_t * volatile tx_ready;                /* filled, waiting for the DMA */
static uint8_t * volatile tx_inflight;             /* currently read by the DMA */
static volatile uint32_t tx_ready_len;

/* dma_mgr resources (shared DMA manager with SPI, unified default_isr) */
static dma_resource_t uart_rx_res;
static dma_resource_t uart_tx_res;

static uint32_t uart_tx_ring_used(uint32_t head, uint32_t tail)
{
    return (head + UART_TX_RING_SIZE - tail) % UART_TX_RING_SIZE;
}

bool uart_tx_enqueue_from_isr(const uint8_t *data, uint32_t len)
{
    uint32_t head;
    uint32_t tail;
    uint32_t free_space;
    uint32_t first;
    BaseType_t woken = pdFALSE;

    if ((data == NULL) || (len == 0U) || (len >= UART_TX_RING_SIZE)) {
        return false;
    }

    head = tx_ring_head;
    tail = tx_ring_tail;
    free_space = (UART_TX_RING_SIZE - 1U) - uart_tx_ring_used(head, tail);
    if (len > free_space) {
        return false;
    }

    first = UART_TX_RING_SIZE - head;
    if (first > len) {
        first = len;
    }
    memcpy(&uart_tx_ring[head], data, first);
    if (len > first) {
        memcpy(uart_tx_ring, data + first, len - first);
    }
    tx_ring_head = (head + len) % UART_TX_RING_SIZE;

    if (uart_rx_sem != NULL) {
        xSemaphoreGiveFromISR(uart_rx_sem, &woken);
        portYIELD_FROM_ISR(woken);
    }
    return true;
}

/**
 * @brief UART2 ISR (driven by the RX-idle event)
 *
 * Trigger: the RX line stays quiet longer than the threshold (20 bit
 * times) -> one batch of data is complete.
 * Action: clear flag -> give the semaphore to wake uart_task -> yield if
 * a higher-priority task was woken.
 */
SDK_DECLARE_EXT_ISR_M(IRQn_UART2, uart2_isr)
void uart2_isr(void)
{
    if (uart_is_rxline_idle(UART_BASE))
    {
        /* uart_clear_rxline_idle_flag rewrites FCR from GPR: IIR and FCR
         * share address 0x28, so clearing the flag by writing IIR would
         * otherwise wipe the FIFO/DMA enable bits (FCR would read 0x8000...)
         * and the RX DMA would stop after the first idle event. */
        uart_clear_rxline_idle_flag(UART_BASE);
        BaseType_t xWoken = pdFALSE;
        xSemaphoreGiveFromISR(uart_rx_sem, &xWoken);
        portYIELD_FROM_ISR(xWoken);
    }
}

/**
 * @brief Init UART2: pins / baudrate / FIFO / DMA mode / RX-idle detect /
 *        IRQ
 *
 * Also registers the current UART parameters (115200/8N1...) with the USB
 * side (usbd_init_line_coding) so the PC serial terminal shows the actual
 * defaults.
 */
void init_board_app_uart(void)
{
    hpm_stat_t stat;
    uart_config_t config = {0};
    struct cdc_line_coding line_coding;

    board_init_uart(UART_BASE);

    uart_default_config(UART_BASE, &config);
    config.fifo_enable = true;
    config.dma_enable = true;
    config.src_freq_in_hz = clock_get_frequency(UART_CLK_NAME);
    config.tx_fifo_level = uart_tx_fifo_trg_not_full;
    config.rx_fifo_level = uart_rx_fifo_trg_not_empty;
    config.rxidle_config.detect_enable = true;
    config.rxidle_config.detect_irq_enable = true;
    config.rxidle_config.idle_cond = uart_rxline_idle_cond_rxline_logic_one;
    config.rxidle_config.threshold = 20;
    stat = uart_init(UART_BASE, &config);
    if (stat != status_success)
    {
        printf("uart hw init FAIL (continue)\n");
        return;
    }
    /* Save the FCR restore value into GPR: uart_init (FINE-FIFO path)
     * configures FCRR@0x18 but leaves GPR@0x3C unset, and the RXIDLE clear
     * path (IIR@0x28 aliases FCR@0x28) restores FCR from GPR. Without this,
     * clearing the idle flag disables FIFO+DMA and the RX chain dies. */
    UART_BASE->GPR = UART_FCR_FIFOE_SET(1) | UART_FCR_DMAE_SET(1);

    uart_enable_irq(UART_BASE, uart_intr_rx_line_idle); /* UART internal IRQ source (IER.ERXIDLE) */
    intc_m_enable_irq_with_priority(IRQn_UART2, 2);     /* CPU INTC, priority 2 */
    printf("uart hw init OK (clk=%uHz)\n", (unsigned)clock_get_frequency(UART_CLK_NAME));

    line_coding.dwDTERate = config.baudrate;
    if (config.word_length == word_length_5_bits)
    {
        line_coding.bDataBits = 5;
    }
    else if (config.word_length == word_length_6_bits)
    {
        line_coding.bDataBits = 6;
    }
    else if (config.word_length == word_length_7_bits)
    {
        line_coding.bDataBits = 7;
    }
    else
    {
        line_coding.bDataBits = 8;
    }
    line_coding.bParityType = config.parity;
    line_coding.bCharFormat = config.num_of_stop_bits;
    usbd_init_line_coding(&line_coding);
}

/**
 * @brief UART TX DMA complete callback (dma_mgr channel TC)
 *
 * Free the buffer the DMA just finished, start the queued one if any, and
 * wake uart_task to drain the software ring into the available buffer.
 */
static void uart_tx_tc_cb(DMA_Type *base, uint32_t channel, void *cb_data_ptr)
{
    (void)base;
    (void)channel;
    (void)cb_data_ptr;

    if (tx_ready != NULL) {
        tx_free = tx_inflight; /* completed buffer becomes fillable again */
        tx_inflight = tx_ready;
        tx_ready = NULL;
        dma_mgr_set_chn_transize(&uart_tx_res, tx_ready_len);
        dma_mgr_set_chn_src_addr(&uart_tx_res,
                                 core_local_mem_to_sys_address(BOARD_RUNNING_CORE, (uint32_t)tx_inflight));
        dma_mgr_enable_channel(&uart_tx_res);
    } else {
        tx_free = tx_inflight;
        tx_inflight = NULL;
    }

    BaseType_t woken = pdFALSE;
    if (uart_rx_sem != NULL) {
        xSemaphoreGiveFromISR(uart_rx_sem, &woken);
        portYIELD_FROM_ISR(woken);
    }
}

/**
 * @brief Init UART2 RX/TX DMA channels (managed by dma_mgr)
 *
 * RX: ring receive - en_infiniteloop lets the DMA wrap after
 * UART_RX_RING_SIZE bytes and keep receiving in background (zero CPU load).
 * TX: ping-pong - started on demand (uart_tx_submit), TC callback
 * starts the queued buffer and frees the completed one.
 */
void init_board_app_dma(void)
{
    dma_mgr_chn_conf_t rx_conf = {0};
    dma_mgr_chn_conf_t tx_conf = {0};

    /* 1. Request DMA channel resources (shared HDMA, allocated by dma_mgr) */
    if (dma_mgr_request_resource(&uart_rx_res) != status_success) {
        printf("uart rx dma resource FAIL (continue)\n");
        return;
    }
    if (dma_mgr_request_resource(&uart_tx_res) != status_success) {
        printf("uart tx dma resource FAIL (continue)\n");
        return;
    }

    /* 2. RX channel: UART2 RBR -> uart_rx_buf, hardware ring, no IRQ */
    rx_conf.en_dmamux = true;
    rx_conf.dmamux_src = UART_DMA_SRC_RX;
    rx_conf.priority = DMA_MGR_CHANNEL_PRIORITY_LOW;
    rx_conf.src_burst_size = DMA_MGR_NUM_TRANSFER_PER_BURST_1T;
    rx_conf.src_mode = DMA_MGR_HANDSHAKE_MODE_HANDSHAKE;      /* RBR read = receive */
    rx_conf.dst_mode = DMA_MGR_HANDSHAKE_MODE_NORMAL;
    rx_conf.src_width = DMA_MGR_TRANSFER_WIDTH_BYTE;
    rx_conf.dst_width = DMA_MGR_TRANSFER_WIDTH_BYTE;
    rx_conf.src_addr_ctrl = DMA_MGR_ADDRESS_CONTROL_FIXED;    /* Fixed source = RBR */
    rx_conf.dst_addr_ctrl = DMA_MGR_ADDRESS_CONTROL_INCREMENT; /* Incrementing dst memory */
    rx_conf.interrupt_mask = DMA_MGR_INTERRUPT_MASK_ALL;       /* Mask RX complete IRQ */
    rx_conf.src_addr = (uint32_t)&UART_BASE->RBR;
    rx_conf.dst_addr = core_local_mem_to_sys_address(BOARD_RUNNING_CORE, (uint32_t)uart_rx_buf);
    rx_conf.size_in_byte = UART_RX_RING_SIZE;
    rx_conf.en_infiniteloop = true; /* Wrap and restart automatically (ring) */
    if (dma_mgr_setup_channel(&uart_rx_res, &rx_conf) != status_success) {
        printf("uart rx dma setup FAIL (continue)\n");
        return;
    }
    dma_mgr_enable_channel(&uart_rx_res);

    /* 3. TX channel: uart memory buffer -> THR, TC IRQ advances TX buffers */
    tx_conf.en_dmamux = true;
    tx_conf.dmamux_src = UART_DMA_SRC_TX;
    tx_conf.priority = DMA_MGR_CHANNEL_PRIORITY_LOW;
    tx_conf.src_burst_size = DMA_MGR_NUM_TRANSFER_PER_BURST_1T;
    tx_conf.src_mode = DMA_MGR_HANDSHAKE_MODE_NORMAL;
    tx_conf.dst_mode = DMA_MGR_HANDSHAKE_MODE_HANDSHAKE;       /* THR write = send */
    tx_conf.src_width = DMA_MGR_TRANSFER_WIDTH_BYTE;
    tx_conf.dst_width = DMA_MGR_TRANSFER_WIDTH_BYTE;
    tx_conf.src_addr_ctrl = DMA_MGR_ADDRESS_CONTROL_INCREMENT; /* Incrementing src memory */
    tx_conf.dst_addr_ctrl = DMA_MGR_ADDRESS_CONTROL_FIXED;     /* Fixed dst = THR */
    /* Mask bits disable interrupts. Leave terminal-count completion enabled. */
    tx_conf.interrupt_mask = DMA_MGR_INTERRUPT_MASK_ALL & ~DMA_MGR_INTERRUPT_MASK_TC;
    tx_conf.src_addr = core_local_mem_to_sys_address(BOARD_RUNNING_CORE, (uint32_t)uart_tx_buf[0]);
    tx_conf.dst_addr = (uint32_t)&UART_BASE->THR;
    tx_conf.size_in_byte = UART_BUF_SIZE;
    if (dma_mgr_setup_channel(&uart_tx_res, &tx_conf) != status_success) {
        printf("uart tx dma setup FAIL (continue)\n");
        return;
    }

    /* 4. TX complete callback + enable DMA0 IRQ */
    dma_mgr_install_chn_tc_callback(&uart_tx_res, uart_tx_tc_cb, NULL);
    dma_mgr_enable_dma_irq_with_priority(&uart_tx_res, 2);
    printf("uart dma OK (rx=ch%u tx=ch%u)\n", uart_rx_res.channel, uart_tx_res.channel);
}

/**
 * @brief Drain UART RX data: ring buffer -> USB write buffer -> submit
 *
 * Called by uart_task after the semaphore wakes it (2ms fallback).
 * The DMA runs a free-wheeling ring (en_infiniteloop); the write position is
 * derived from the remaining transfer size, so front/rear distance is the
 * backlog. Each call copies at most UART_BUF_SIZE bytes per USB buffer and
 * loops while buffers are free, so a large backlog never overflows a single
 * IN buffer (that was the old 1KB-buffer/4KB-ring inconsistency).
 *
 * Overrun detection: the DMA position is sampled often enough (>= every 2ms,
 * i.e. <= ~500B at 2Mbaud) that it cannot lap the 16KB ring between two
 * samples, so "bytes produced since the last sample" is exact. If it exceeds
 * the free space that was left, the difference has been overwritten unseen -
 * that count is added to rx_overrun.
 */
void uart_handle_rx_data(void)
{
    uint32_t guard;
    uint32_t submitted = 0;

    if (!usb_device_is_configured(USB_BUS_ID)) {
        return;
    }

    for (guard = 0; guard < 4U; guard++) {
        uint32_t dma_remaining_size = 0;
        uint32_t rear, produced, pending_before, free_space, lost, pending;
        uint32_t chunk, first;
        uint8_t *usb_wr_buf_ptr;

        /* Derive the DMA write position in the ring from the remaining size */
        dma_mgr_get_chn_remaining_transize(&uart_rx_res, &dma_remaining_size);
        rear = (UART_RX_RING_SIZE - dma_remaining_size) % UART_RX_RING_SIZE;
        rx_rear_index = rear;

        /* Bytes written by the DMA since the previous drain */
        produced = (rear + UART_RX_RING_SIZE - s_rx_last_rear) % UART_RX_RING_SIZE;

        /* Backlog at the previous sample: anything the DMA wrote beyond the
         * then-free space overwrote undrained bytes */
        pending_before = (s_rx_last_rear + UART_RX_RING_SIZE - rx_front_index) % UART_RX_RING_SIZE;
        free_space = UART_RX_RING_SIZE - pending_before;
        lost = (produced > free_space) ? (produced - free_space) : 0;
        if (lost != 0U) {
            if (s_uart_stats.rx_overrun == 0U) {
                /* One line on the first loss only (field diagnostics) */
                printf("uart rx overrun: %u bytes lost (ring %u)\n",
                       (unsigned)lost, (unsigned)UART_RX_RING_SIZE);
            }
            s_uart_stats.rx_overrun += lost;
        }
        s_rx_last_rear = rear;

        pending = (rear + UART_RX_RING_SIZE - rx_front_index) % UART_RX_RING_SIZE;
        if (pending == 0U) {
            return;
        }
        if (pending > s_uart_stats.rx_high_water) {
            s_uart_stats.rx_high_water = pending;
        }

        usb_wr_buf_ptr = usbd_get_write_buffer_ptr();
        if (usb_wr_buf_ptr == NULL) {
            /* Both IN buffers busy. This alone is normal: on a continuous
             * stream the two 1KB buffers are almost always in flight, and the
             * data simply waits in the 16KB ring. Only report congestion when
             * the ring is already half full AND nothing could be submitted -
             * that is the state that precedes real data loss. */
            if ((submitted == 0U) && (pending >= (UART_RX_RING_SIZE / 2U))) {
                s_uart_stats.rx_stall++;
            }
            return;
        }

        /* Copy at most one IN buffer's worth, handling the ring wrap */
        chunk = (pending > UART_BUF_SIZE) ? UART_BUF_SIZE : pending;
        first = UART_RX_RING_SIZE - rx_front_index;
        if (first > chunk) {
            first = chunk;
        }
        memcpy(usb_wr_buf_ptr, &uart_rx_buf[rx_front_index], first);
        if (chunk > first) {
            memcpy(usb_wr_buf_ptr + first, uart_rx_buf, chunk - first);
        }
        rx_front_index = (rx_front_index + chunk) % UART_RX_RING_SIZE;
        s_uart_stats.rx_bytes += chunk;
        submitted++;

        usbd_write_done(chunk);
    }
}

/**
 * @brief Submit a filled TX buffer to the DMA (PC -> UART direction)
 *
 * The caller owns the filled buffer and holds the task critical section.
 * Start immediately if idle, otherwise queue it for uart_tx_tc_cb.
 */
static void uart_tx_submit(uint8_t *buffer, uint32_t len)
{
    if (tx_inflight == NULL) {
        tx_inflight = buffer;
        tx_free = (tx_inflight == uart_tx_buf[0]) ? uart_tx_buf[1] : uart_tx_buf[0];
        dma_mgr_set_chn_transize(&uart_tx_res, len);
        dma_mgr_set_chn_src_addr(&uart_tx_res,
                                 core_local_mem_to_sys_address(BOARD_RUNNING_CORE, (uint32_t)tx_inflight));
        dma_mgr_enable_channel(&uart_tx_res);
    } else {
        tx_ready = buffer;
        tx_ready_len = len;
        tx_free = NULL;
    }
}

/**
 * @brief Drain the software TX ring into the DMA ping-pong buffers.
 *
 * This runs in uart_task context. The USB callback only appends to the ring,
 * so it never waits for UART hardware and never touches DMA state.
 */
void uart_handle_tx_data(void)
{
    /* Fill at most both DMA buffers per task iteration, so RX also gets CPU. */
    for (uint32_t guard = 0; guard < 2U; guard++) {
        taskENTER_CRITICAL();
        uint8_t *buffer = tx_free;
        uint32_t head = tx_ring_head;
        uint32_t tail = tx_ring_tail;
        uint32_t used = uart_tx_ring_used(head, tail);
        uint32_t chunk;
        uint32_t first;

        if ((buffer == NULL) || (used == 0U)) {
            taskEXIT_CRITICAL();
            return;
        }

        /* Reserve the buffer before allowing the completion ISR to run. The
         * ISR may free the other buffer while this one is being filled. */
        tx_free = NULL;
        taskEXIT_CRITICAL();

        chunk = (used > UART_BUF_SIZE) ? UART_BUF_SIZE : used;
        first = UART_TX_RING_SIZE - tail;
        if (first > chunk) {
            first = chunk;
        }
        memcpy(buffer, &uart_tx_ring[tail], first);
        if (chunk > first) {
            memcpy(buffer + first, uart_tx_ring, chunk - first);
        }
        /* Publish consumed bytes and DMA ownership together. Keep the copy
         * outside the critical section to allow USB and UART RX interrupts. */
        taskENTER_CRITICAL();
        tx_ring_tail = (tail + chunk) % UART_TX_RING_SIZE;
        uart_tx_submit(buffer, chunk);
        taskEXIT_CRITICAL();
    }
}

/**
 * @brief Reconfigure UART2 per the PC-set serial parameters (baud sync)
 *
 * Trigger: PC terminal sends SET_LINE_CODING ->
 * usbd_cdc_acm_set_line_coding -> this function.
 *
 * uart_init resets all UART registers, so RX-idle detection and its IRQ
 * must be re-applied here (same set as in init_board_app_uart) or the
 * RX chain silently stops after a baudrate change.
 */
void reinit_board_app_uart(struct cdc_line_coding* line_coding)
{
    hpm_stat_t stat;
    uart_config_t config = {0};

    uart_default_config(UART_BASE, &config);

    config.baudrate = line_coding->dwDTERate;
    if (line_coding->bDataBits == 5)
    {
        config.word_length = word_length_5_bits;
    }
    else if (line_coding->bDataBits == 6)
    {
        config.word_length = word_length_6_bits;
    }
    else if (line_coding->bDataBits == 7)
    {
        config.word_length = word_length_7_bits;
    }
    else
    {
        config.word_length = word_length_8_bits;
    }
    config.parity = line_coding->bParityType;
    config.num_of_stop_bits = line_coding->bCharFormat;

    config.fifo_enable = true;
    config.dma_enable = true;
    config.src_freq_in_hz = clock_get_frequency(UART_CLK_NAME);
    config.tx_fifo_level = uart_tx_fifo_trg_not_full;
    config.rx_fifo_level = uart_rx_fifo_trg_not_empty;
    config.rxidle_config.detect_enable = true;
    config.rxidle_config.detect_irq_enable = true;
    config.rxidle_config.idle_cond = uart_rxline_idle_cond_rxline_logic_one;
    config.rxidle_config.threshold = 20;
    stat = uart_init(UART_BASE, &config);
    if (stat != status_success)
    {
        printf("uart reinit FAIL (continue)\n");
        return;
    }
    uart_enable_irq(UART_BASE, uart_intr_rx_line_idle);

    /* uart_init reset the UART, so bytes received before/during the reset are
     * stale (garbage or out of order). Drop the ring residue: the next drain
     * starts from the current DMA position, keeping only post-reinit data. */
    uint32_t rem = 0;
    dma_mgr_get_chn_remaining_transize(&uart_rx_res, &rem);
    rx_rear_index = (UART_RX_RING_SIZE - rem) % UART_RX_RING_SIZE;
    rx_front_index = rx_rear_index;
    /* Resync the overrun tracker too, otherwise the first post-reinit drain
     * would count the discarded residue as lost data. */
    s_rx_last_rear = rx_rear_index;
}
