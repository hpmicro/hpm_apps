/**
 * @file can_slave.c
 * @brief CAN frame echo, periodic broadcast and configuration pause/resume.
 */

#include "can_slave.h"

#include <stdio.h>
#include <string.h>
#include "board.h"
#include "hpm_mcan_drv.h"

#define CAN_BASE BOARD_APP_CAN_BASE /* HPM_MCAN4 */
#define CAN_IRQ  BOARD_APP_CAN_IRQn /* IRQn_MCAN4 */

/* Fixed rates, agreed with the host (usb6in1) CAN page. */
#define SLAVE_BAUD      500000U /* arbitration baudrate */
#define SLAVE_DATA_BAUD 2000000U /* FD data phase baudrate (BRS) */

/* ---- Test helper: periodic broadcast ------------------------------------
 * Emits one frame every SLAVE_CAN_PERIODIC_PERIOD_MS so a listener-only node
 * (the usb6in1 host board in "listen only" mode) has something to receive:
 * the echo path can never do that, because it only replies to frames it got.
 * Set SLAVE_CAN_PERIODIC_TX to 0 for the normal echo-only behaviour. */
#define SLAVE_CAN_PERIODIC_TX        1
#define SLAVE_CAN_PERIODIC_PERIOD_MS 1000U
#define SLAVE_CAN_PERIODIC_ID        0x321U

/* MCAN message RAM: HPM6E00 requires it in AHB SRAM */
ATTR_PLACE_AT(".ahb_sram") static uint32_t mcan_msg_buf[MCAN_MSG_BUF_SIZE_IN_WORDS];

static uint32_t g_src_clk;
static bool paused;
static uint32_t current_baud = SLAVE_BAUD;
static uint32_t current_data_baud = SLAVE_DATA_BAUD;
static bool current_fd = true;

static volatile bool rx_pending;
static volatile mcan_rx_message_t rx_frame;

#if SLAVE_CAN_PERIODIC_TX
static uint32_t periodic_ticks; /* 10ms tick counter */
static uint8_t periodic_seq;
#endif

SDK_DECLARE_EXT_ISR_M(CAN_IRQ, can_isr)
void can_isr(void)
{
    uint32_t flags = mcan_get_interrupt_flags(CAN_BASE);
    if ((flags & MCAN_INT_RXFIFO0_NEW_MSG) != 0U) {
        mcan_read_rxfifo(CAN_BASE, 0, (mcan_rx_message_t *)&rx_frame);
        rx_pending = true;
    }
    mcan_clear_interrupt_flags(CAN_BASE, flags);
}

/* Print + echo the last received frame back onto the bus */
static void echo_frame(void)
{
    uint32_t id = rx_frame.use_ext_id ? rx_frame.ext_id : rx_frame.std_id;
    uint8_t len = mcan_get_message_size_from_dlc(rx_frame.dlc);
    printf("[can-slave] RX id=0x%X dlc=%u%s%s%s: ", id, rx_frame.dlc,
           rx_frame.use_ext_id ? " EXT" : "",
           rx_frame.rtr ? " RTR" : "",
           rx_frame.canfd_frame ? (rx_frame.bitrate_switch ? " FD/BRS" : " FD") : "");
    for (uint32_t i = 0; i < len; i++) {
        printf("%02X ", rx_frame.data_8[i]);
    }
    printf("\n");

    mcan_tx_frame_t tx;
    if (rx_frame.use_ext_id) {
        mcan_init_tx_frame_ext(&tx, rx_frame.ext_id, rx_frame.dlc);
    } else {
        mcan_init_tx_frame_std(&tx, rx_frame.std_id, rx_frame.dlc);
    }
    tx.rtr = rx_frame.rtr;
    tx.canfd_frame = rx_frame.canfd_frame;
    tx.bitrate_switch = rx_frame.bitrate_switch;
    /* The SDK template helpers clamp DLC to 8 for classic CAN. Restore the
     * received DLC so FD frames retain their full payload length. */
    tx.dlc = rx_frame.dlc;
    memcpy(tx.data_8, rx_frame.data_8, len);
    uint32_t fifo_index;
    if (mcan_transmit_via_txfifo_nonblocking(CAN_BASE, &tx, &fifo_index) == status_success) {
        printf("[can-slave] echo sent\n");
    } else {
        printf("[can-slave] echo FAIL\n");
    }
}

void can_slave_init(void)
{
    mcan_msg_buf_attr_t attr;
    attr.ram_base = (uint32_t)mcan_msg_buf;
    attr.ram_size = sizeof(mcan_msg_buf);
    if (mcan_set_msg_buf_attr(CAN_BASE, &attr) != status_success) {
        printf("[can-slave] msg buf setup FAIL\n");
        while (1) {
        }
    }
    board_init_can(CAN_BASE);                 /* PZ00/PZ01 = MCAN4 TXD/RXD */
    board_can_transceiver_phy_set(CAN_BASE, true);
    g_src_clk = board_init_can_clock(CAN_BASE);

    (void)can_slave_set_config(SLAVE_BAUD, true, SLAVE_DATA_BAUD);

#if SLAVE_CAN_PERIODIC_TX
    printf("[can-slave] periodic TX enabled: 0x%X every %ums (listen-only test)\n",
           (unsigned)SLAVE_CAN_PERIODIC_ID, (unsigned)SLAVE_CAN_PERIODIC_PERIOD_MS);
#endif
}

/* Apply (or re-apply) the node configuration. Also used at run time by
 * slave_cmd.c when the host pushes new rates over the UART bridge. */
int can_slave_set_config(uint32_t baud, bool fd, uint32_t data_baud)
{
    mcan_msg_buf_attr_t attr;
    mcan_config_t cfg;

    mcan_disable_interrupts(CAN_BASE, MCAN_INT_RXFIFO0_NEW_MSG);
    intc_m_disable_irq(CAN_IRQ);
    mcan_deinit(CAN_BASE);

    /* The message RAM binding must be redone after every deinit */
    attr.ram_base = (uint32_t)mcan_msg_buf;
    attr.ram_size = sizeof(mcan_msg_buf);
    if (mcan_set_msg_buf_attr(CAN_BASE, &attr) != status_success) {
        return -1;
    }

    mcan_get_default_config(CAN_BASE, &cfg);
    cfg.baudrate = baud;
    cfg.mode = paused ? mcan_mode_listen_only : mcan_mode_normal;
    cfg.enable_canfd = fd;
    cfg.baudrate_fd = (data_baud != 0U) ? data_baud : baud;
    if (fd && (cfg.baudrate_fd > 1000000U)) {
        cfg.enable_tdc = true; /* data phase above ~1M needs TDC */
    }
    mcan_get_default_ram_config(CAN_BASE, &cfg.ram_config, fd);
    if (mcan_init(CAN_BASE, &cfg, g_src_clk) != status_success) {
        printf("[can-slave] MCAN init FAIL (baud=%u fd=%u data=%u)\n",
               (unsigned)baud, (unsigned)fd, (unsigned)cfg.baudrate_fd);
        return -2;
    }

    current_baud = baud;
    current_data_baud = cfg.baudrate_fd;
    current_fd = fd;
    rx_pending = false;

    mcan_enable_interrupts(CAN_BASE, MCAN_INT_RXFIFO0_NEW_MSG);
    intc_m_enable_irq_with_priority(CAN_IRQ, 1);

    printf("[can-slave] cfg applied: %u bps, %s (data %u)\n", (unsigned)baud,
           fd ? "FD" : "classic", (unsigned)cfg.baudrate_fd);
    return 0;
}

void can_slave_pause(void)
{
    paused = true;
    mcan_disable_interrupts(CAN_BASE, MCAN_INT_RXFIFO0_NEW_MSG);
    intc_m_disable_irq(CAN_IRQ);
    mcan_deinit(CAN_BASE);
    rx_pending = false;
}

int can_slave_resume(void)
{
    paused = false;
    int result = can_slave_set_config(current_baud, current_fd, current_data_baud);
    if (result != 0) {
        can_slave_pause();
    }
    return result;
}

#if SLAVE_CAN_PERIODIC_TX
/* Called from can_slave_poll() every 10ms tick: broadcast one frame per period
 * so a passive (listen-only) receiver has traffic to show. */
static void can_slave_periodic_tx(void)
{
    mcan_tx_frame_t tx;
    uint32_t fifo_index;

    if (++periodic_ticks < (SLAVE_CAN_PERIODIC_PERIOD_MS / 10U)) {
        return;
    }
    periodic_ticks = 0;

    mcan_init_tx_frame_std(&tx, SLAVE_CAN_PERIODIC_ID, 8U);
    for (uint32_t i = 0; i < 8U; i++) {
        tx.data_8[i] = (uint8_t)(periodic_seq + i);
    }
    periodic_seq++;

    /* Non-blocking: if the bus has no other node the MCU keeps retrying in
     * hardware; never block the emulator loop on it. */
    if (mcan_transmit_via_txfifo_nonblocking(CAN_BASE, &tx, &fifo_index) == status_success) {
        printf("[can-slave] periodic TX 0x%X seq=%u\n",
               (unsigned)SLAVE_CAN_PERIODIC_ID, (unsigned)periodic_seq);
    }
}
#endif

void can_slave_poll(void)
{
    if (paused) {
        return;
    }
    if (rx_pending) {
        rx_pending = false;
        echo_frame();
    }
#if SLAVE_CAN_PERIODIC_TX
    can_slave_periodic_tx();
#endif
}
