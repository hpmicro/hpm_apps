/**
 * @file tun_can.c
 * @brief CAN and CAN FD commands, asynchronous receive and state events.
 */

/*
 * usb6in1_converter CAN tunnel
 *
 * - USB endpoints/buffers/semaphores are centralized in usb_ep.c
 *   (EP_CAN_OUT 0x06 / EP_CAN_IN 0x86).
 * - MCAN business: configurable mode, RX FIFO IRQ + TX queue.
 * - The TX queue (usb_tx_queue) is the merge point of TX responses and
 *   RX notifications; usb_tx_task sends them one by one through the IN
 *   endpoint - this solves the single-in-flight IN endpoint arbitration.
 *
 * Statistics (g_tx_cnt/g_rx_cnt/g_txq_drop) back the STATUS command and
 * are never silently dropped: a full queue increments g_txq_drop.
 */

#include "FreeRTOS.h"
#include "task.h"
#include "semphr.h"
#include <stdio.h>
#include <string.h>
#include "board.h"
#include "hpm_mcan_drv.h"
#include "hpm_csr_drv.h"
#include "hpm_clock_drv.h"
#include "usb_desc.h"
#include "tun_proto.h"

#define CAN_BASE BOARD_APP_CAN_BASE /* HPM_MCAN3 */

/* ==================== Handoff symbols from usb_ep.c ==================== */
extern SemaphoreHandle_t can_cmd_sem;
extern SemaphoreHandle_t can_in_sem;
extern uint8_t can_tun_buf[];
void usb_ep_start_write(uint8_t ep, uint8_t *data, uint32_t len);

/* ==================== TX queue (created in main.c; enqueued by
 *                        mcan3_isr / send_response) ==================== */
typedef struct {
    uint16_t len;
    uint8_t  data[CAN_TXQ_ITEM_SIZE];
} can_tx_item_t;
extern QueueHandle_t usb_tx_queue;

/* MCAN message RAM: HPM5361 requires it in AHB SRAM */
ATTR_PLACE_AT(".ahb_sram") uint32_t mcan_msg_buf[MCAN_MSG_BUF_SIZE_IN_WORDS];

/* Statistics / current effective config */
static volatile uint32_t g_tx_cnt;   /* frames accepted into the MCAN TX FIFO  */
static volatile uint32_t g_tx_done;  /* frames that actually left the TX FIFO  */
static volatile uint32_t g_rx_cnt;
static volatile uint32_t g_rx_lost;  /* frames dropped by an RX FIFO overrun   */
static volatile uint32_t g_txq_drop;
static uint32_t g_can_src_clk_freq;
static uint32_t g_cyc_per_us;        /* CPU cycles per microsecond, 0 = unknown */
/* Default: normal mode - the tool is meant to sit on a real CAN bus. Loopback
 * is still one click away and is the right choice for single-board self test. */
static mcan_node_mode_t g_mode = mcan_mode_normal;
static uint32_t g_baudrate = 500000;
static uint32_t g_baudrate_fd = 500000; /* FD data phase; used when BRS is set */
static bool g_canfd = false;

/* Interrupts we need: frames + the failure/state changes that used to be
 * invisible (RX FIFO overrun, bus-off, error warning/passive) + TX complete
 * so "sent" can mean "on the bus" and not merely "queued". */
#define CAN_IRQ_BITS (MCAN_INT_RXFIFO0_NEW_MSG | MCAN_INT_RXFIFO0_MSG_LOST | \
                      MCAN_INT_BUS_OFF_STATUS | MCAN_INT_WARNING_STATUS |    \
                      MCAN_INT_ERROR_PASSIVE | MCAN_INT_TX_COMPLETED |       \
                      MCAN_INT_TX_EVT_FIFO_NEW_ENTRY)

/* Monotonic microsecond timebase for frame/event notifications.
 * Sampled while handling the RX interrupt. This is a software arrival
 * timestamp and includes interrupt latency. It is still more useful than
 * the host arrival time, which includes USB scheduling jitter. Wraps ~71min. */
static inline uint32_t can_now_us(void)
{
    if (g_cyc_per_us == 0U) {
        return 0U;
    }
    return (uint32_t)(hpm_csr_get_core_mcycle() / g_cyc_per_us);
}

/* Enqueue one CAN_OP_EVENT notification (safe from ISR when from_isr = true). */
static void send_event(bool from_isr, uint8_t type, uint8_t code, uint32_t value)
{
    can_tx_item_t item;
    uint8_t *p = item.data;
    uint32_t ts = can_now_us();

    p[0] = TUN_ID_CAN;
    p[1] = CAN_OP_EVENT;
    p[2] = CAN_ST_OK;
    p[3] = (uint8_t)(CAN_EVENT_PAYLOAD_LEN & 0xFF);
    p[4] = (uint8_t)((CAN_EVENT_PAYLOAD_LEN >> 8) & 0xFF);
    p[5] = type;
    p[6] = code;
    p[7] = 0;
    p[8] = 0;
    p[9]  = (uint8_t)(ts & 0xFF);
    p[10] = (uint8_t)((ts >> 8) & 0xFF);
    p[11] = (uint8_t)((ts >> 16) & 0xFF);
    p[12] = (uint8_t)((ts >> 24) & 0xFF);
    p[13] = (uint8_t)(value & 0xFF);
    p[14] = (uint8_t)((value >> 8) & 0xFF);
    p[15] = (uint8_t)((value >> 16) & 0xFF);
    p[16] = (uint8_t)((value >> 24) & 0xFF);
    item.len = TUN_RESP_HEADER_LEN + CAN_EVENT_PAYLOAD_LEN;

    if (from_isr) {
        BaseType_t woken = pdFALSE;
        if (xQueueSendFromISR(usb_tx_queue, &item, &woken) != pdTRUE) {
            g_txq_drop++;
        }
        portYIELD_FROM_ISR(woken);
    } else if (xQueueSend(usb_tx_queue, &item, pdMS_TO_TICKS(20)) != pdTRUE) {
        g_txq_drop++;
    }
}

/* ==================== MCAN RX IRQ: frame -> RX notification frame ->
 *                        enqueue to TX queue ==================== */
SDK_DECLARE_EXT_ISR_M(BOARD_APP_CAN_IRQn, mcan3_isr)
void mcan3_isr(void)
{
    BaseType_t woken = pdFALSE;
    uint32_t flags = mcan_get_interrupt_flags(CAN_BASE);

    /* --- New frame: pack into a CAN_OP_RX notification (with timestamp) --- */
    if ((flags & MCAN_INT_RXFIFO0_NEW_MSG) != 0U) {
        mcan_rx_message_t rx;
        while (mcan_read_rxfifo(CAN_BASE, 0, &rx) == status_success) {
            uint8_t data_len = mcan_get_message_size_from_dlc(rx.dlc);
            uint32_t ts = can_now_us();
            can_tx_item_t item;
            uint8_t *p = item.data;
            p[0] = TUN_ID_CAN;
            p[1] = CAN_OP_RX;
            p[2] = CAN_ST_OK;
            p[3] = (uint8_t)((CAN_RX_PAYLOAD_FIXED + data_len) & 0xFF);
            p[4] = (uint8_t)(((CAN_RX_PAYLOAD_FIXED + data_len) >> 8) & 0xFF);
            p[5] = (rx.use_ext_id ? CAN_FLAG_EXT_ID : 0) |
                   (rx.rtr ? CAN_FLAG_RTR : 0) |
                   (rx.canfd_frame ? CAN_FLAG_CANFD : 0) |
                   (rx.bitrate_switch ? CAN_FLAG_BRS : 0);
            uint32_t id = rx.use_ext_id ? rx.ext_id : rx.std_id;
            p[6] = (uint8_t)(id & 0xFF);
            p[7] = (uint8_t)((id >> 8) & 0xFF);
            p[8] = (uint8_t)((id >> 16) & 0xFF);
            p[9] = (uint8_t)((id >> 24) & 0xFF);
            p[10] = rx.dlc;
            p[11] = (uint8_t)(ts & 0xFF);
            p[12] = (uint8_t)((ts >> 8) & 0xFF);
            p[13] = (uint8_t)((ts >> 16) & 0xFF);
            p[14] = (uint8_t)((ts >> 24) & 0xFF);
            memcpy(&p[15], rx.data_8, data_len);
            item.len = TUN_RESP_HEADER_LEN + CAN_RX_PAYLOAD_FIXED + data_len;
            g_rx_cnt++;
            if (xQueueSendFromISR(usb_tx_queue, &item, &woken) != pdTRUE) {
                g_txq_drop++; /* queue full, drop (statistics not silent) */
            }
        }
    }

    /* --- RX FIFO overrun: frames were lost before we could read them --- */
    if ((flags & MCAN_INT_RXFIFO0_MSG_LOST) != 0U) {
        g_rx_lost++;
        send_event(true, CAN_EVT_RX_OVERFLOW, 0, g_rx_lost);
    }

    /* --- Bus state changes: previously invisible on the host side --- */
    if ((flags & (MCAN_INT_BUS_OFF_STATUS | MCAN_INT_WARNING_STATUS | MCAN_INT_ERROR_PASSIVE)) != 0U) {
        mcan_error_count_t ec;
        mcan_protocol_status_t ps;
        mcan_get_error_counter(CAN_BASE, &ec);
        mcan_get_protocol_status(CAN_BASE, &ps);
        uint32_t tec_rec = ((uint32_t)ec.transmit_error_count << 8) | ec.receive_error_count;
        if ((flags & MCAN_INT_BUS_OFF_STATUS) != 0U) {
            send_event(true, CAN_EVT_BUS_OFF, ps.in_bus_off_state ? 0 : 1, tec_rec);
        }
        if ((flags & MCAN_INT_ERROR_PASSIVE) != 0U) {
            send_event(true, CAN_EVT_ERR_PASSIVE, ps.in_error_passive_state ? 0 : 1, tec_rec);
        }
        if ((flags & MCAN_INT_WARNING_STATUS) != 0U) {
            send_event(true, CAN_EVT_ERR_WARNING, ps.in_warning_state ? 0 : 1, tec_rec);
        }
    }

    /* --- Transmission completed ---
     * The TX Event FIFO is drained here so it can never fill up, but the
     * "really on the bus" count is derived from TXBRP (see handle_status):
     * a TXBRP bit stays set while its frame is still waiting for the bus,
     * so pending frames can never be mistaken for sent ones. */
    if ((flags & (MCAN_INT_TX_COMPLETED | MCAN_INT_TX_EVT_FIFO_NEW_ENTRY)) != 0U) {
        mcan_tx_event_fifo_elem_t evt;
        while (mcan_read_tx_evt_fifo(CAN_BASE, &evt) == status_success) {
            /* element consumed; counting happens in STATUS via TXBRP */
        }
    }

    mcan_clear_interrupt_flags(CAN_BASE, flags);
    portYIELD_FROM_ISR(woken);
}

/* ==================== Send response/notification frame (enqueue) ==================== */
static void send_response(uint8_t op, uint8_t status, const uint8_t *payload, uint32_t payload_len)
{
    can_tx_item_t item;
    item.data[0] = TUN_ID_CAN;
    item.data[1] = op;
    item.data[2] = status;
    item.data[3] = (uint8_t)(payload_len & 0xFF);
    item.data[4] = (uint8_t)((payload_len >> 8) & 0xFF);
    if ((payload_len > 0) && (payload != NULL)) {
        memcpy(&item.data[TUN_RESP_HEADER_LEN], payload, payload_len);
    }
    item.len = TUN_RESP_HEADER_LEN + payload_len;
    if (xQueueSend(usb_tx_queue, &item, pdMS_TO_TICKS(50)) != pdTRUE) {
        g_txq_drop++;
    }
}

/* ==================== Reconfigure MCAN (disable IRQ -> deinit -> init ->
 *                        enable IRQ) ==================== */
static hpm_stat_t mcan_reconfigure(mcan_node_mode_t mode, uint32_t baudrate,
                                   bool canfd, uint32_t baudrate_fd)
{
    mcan_disable_interrupts(CAN_BASE, CAN_IRQ_BITS);
    intc_m_disable_irq(BOARD_APP_CAN_IRQn);

    mcan_deinit(CAN_BASE);

    mcan_msg_buf_attr_t attr;
    attr.ram_base = (uint32_t)mcan_msg_buf;
    attr.ram_size = sizeof(mcan_msg_buf);
    mcan_set_msg_buf_attr(CAN_BASE, &attr);

    mcan_config_t cfg;
    mcan_get_default_config(CAN_BASE, &cfg);
    cfg.baudrate = baudrate;
    cfg.mode = mode;
    cfg.enable_canfd = canfd;
    if (canfd) {
        cfg.baudrate_fd = baudrate_fd;
        /* Data phase above ~1Mbps needs TDC (transceiver loop-delay
         * compensation); ssp_offset 0 lets the driver pick the default. */
        if (baudrate_fd > 1000000U) {
            cfg.enable_tdc = true;
        }
        mcan_get_default_ram_config(CAN_BASE, &cfg.ram_config, true);
    }
    hpm_stat_t st = mcan_init(CAN_BASE, &cfg, g_can_src_clk_freq);

    if (st == status_success) {
        g_mode = mode;
        g_baudrate = baudrate;
        g_canfd = canfd;
        g_baudrate_fd = baudrate_fd;
        /* The counters describe one configuration, not the whole power cycle:
         * a re-init drops whatever was pending in the TX FIFO, so keeping the
         * old numbers would make "submitted - pending" meaningless. Resetting
         * here also makes a switch into listen-only start from a clean slate. */
        g_tx_cnt = 0;
        g_tx_done = 0;
        g_rx_cnt = 0;
        g_rx_lost = 0;
        g_txq_drop = 0;
        /* Initialization can generate state-change flags. Start observing
         * runtime transitions after the new configuration is established. */
        mcan_clear_interrupt_flags(CAN_BASE, MCAN_INT_BUS_OFF_STATUS |
                                  MCAN_INT_WARNING_STATUS | MCAN_INT_ERROR_PASSIVE);
        mcan_enable_interrupts(CAN_BASE, CAN_IRQ_BITS);
        intc_m_enable_irq_with_priority(BOARD_APP_CAN_IRQn, 1);
    }
    return st;
}

/* ==================== Command handlers ==================== */
/* CAN_OP_TX payload: flags(1) | id(4 LE) | dlc(1) | data(0..64) */
static void handle_tx(uint32_t len)
{
    uint8_t *p = &can_tun_buf[TUN_HEADER_LEN];
    if (len < CAN_TX_PAYLOAD_FIXED) {
        send_response(CAN_OP_TX, CAN_ST_ERR, NULL, 0);
        return;
    }
    uint8_t flags = p[0];
    /* RTR is a classic-CAN concept: reject it on FD frames. */
    if ((flags & CAN_FLAG_CANFD) && (flags & CAN_FLAG_RTR)) {
        send_response(CAN_OP_TX, CAN_ST_ERR, NULL, 0);
        return;
    }
    uint32_t id = (uint32_t)p[1] | ((uint32_t)p[2] << 8) | ((uint32_t)p[3] << 16) | ((uint32_t)p[4] << 24);
    uint8_t dlc = p[5];
    uint8_t data_len = mcan_get_message_size_from_dlc(dlc);
    if (((flags & CAN_FLAG_EXT_ID) == 0U && id > 0x7FFU) ||
        ((flags & CAN_FLAG_EXT_ID) != 0U && id > 0x1FFFFFFFU) ||
        ((flags & CAN_FLAG_RTR) && data_len != 0U) ||
        (data_len > CAN_FD_MAX_DATA) || ((CAN_TX_PAYLOAD_FIXED + data_len) > len)) {
        send_response(CAN_OP_TX, CAN_ST_ERR, NULL, 0);
        return;
    }

    mcan_tx_frame_t tx;
    memset(&tx, 0, sizeof(tx));
    tx.use_ext_id = (flags & CAN_FLAG_EXT_ID) ? 1 : 0;
    tx.rtr = (flags & CAN_FLAG_RTR) ? 1 : 0;
    tx.canfd_frame = (flags & CAN_FLAG_CANFD) ? 1 : 0;
    tx.bitrate_switch = (flags & CAN_FLAG_BRS) ? 1 : 0;
    if (tx.use_ext_id) {
        tx.ext_id = id;
    } else {
        tx.std_id = (uint16_t)id;
    }
    tx.dlc = dlc;
    memcpy(tx.data_8, &p[CAN_TX_PAYLOAD_FIXED], data_len);

    /* Non-blocking enqueue: the command channel must never stall on bus
     * state (no ACK / BRS mismatch), MCAN retransmits in hardware. */
    uint32_t fifo_index;
    hpm_stat_t st = mcan_transmit_via_txfifo_nonblocking(CAN_BASE, &tx, &fifo_index);
    if (st == status_success) {
        g_tx_cnt++;
    }
    send_response(CAN_OP_TX, st == status_success ? CAN_ST_OK : CAN_ST_ERR, NULL, 0);
}

/* CAN_OP_CONFIG: subcommand 1B + params; response reads back the current
 * config mode(1B)|baudrate(4B LE)|canfd(1B)|baudrate_fd(4B LE) */
static void handle_config(uint32_t len)
{
    uint8_t *p = &can_tun_buf[TUN_HEADER_LEN];
    if (len < 1) {
        send_response(CAN_OP_CONFIG, CAN_ST_ERR, NULL, 0);
        return;
    }
    hpm_stat_t st = status_success;
    uint8_t sub = p[0];
    switch (sub) {
        case CAN_SUB_MODE:
            if (len < 2) {
                st = status_invalid_argument;
                break;
            }
            /* Mode map (0=normal, 1=internal loopback, 3=listen-only).
             * 2 (external loopback) was removed: it could fake a successful
             * transmission without any other node on the bus, which made it
             * useless for the two-device reference setup. The value is kept
             * reserved so the wire numbers of the other modes do not shift. */
            if ((p[1] == 2U) || (p[1] > 3U)) {
                st = status_invalid_argument;
                break;
            }
            st = mcan_reconfigure((mcan_node_mode_t)p[1], g_baudrate, g_canfd, g_baudrate_fd);
            break;
        case CAN_SUB_BAUDRATE:
            if (len < 5) {
                st = status_invalid_argument;
                break;
            }
            {
                uint32_t br = (uint32_t)p[1] | ((uint32_t)p[2] << 8) |
                              ((uint32_t)p[3] << 16) | ((uint32_t)p[4] << 24);
                st = mcan_reconfigure(g_mode, br, g_canfd, g_baudrate_fd);
            }
            break;
        case CAN_SUB_CANFD:
            if (len < 2) {
                st = status_invalid_argument;
                break;
            }
            st = mcan_reconfigure(g_mode, g_baudrate, (p[1] != 0U), g_baudrate_fd);
            break;
        case CAN_SUB_DATA_BAUD:
            if (len < 5) {
                st = status_invalid_argument;
                break;
            }
            {
                uint32_t br = (uint32_t)p[1] | ((uint32_t)p[2] << 8) |
                              ((uint32_t)p[3] << 16) | ((uint32_t)p[4] << 24);
                st = mcan_reconfigure(g_mode, g_baudrate, g_canfd, br);
            }
            break;
        default:
            break; /* CAN_SUB_GET: just read back the current config */
    }

    uint8_t resp[10];
    resp[0] = (uint8_t)g_mode;
    resp[1] = (uint8_t)(g_baudrate & 0xFF);
    resp[2] = (uint8_t)((g_baudrate >> 8) & 0xFF);
    resp[3] = (uint8_t)((g_baudrate >> 16) & 0xFF);
    resp[4] = (uint8_t)((g_baudrate >> 24) & 0xFF);
    resp[5] = g_canfd ? 1 : 0;
    resp[6] = (uint8_t)(g_baudrate_fd & 0xFF);
    resp[7] = (uint8_t)((g_baudrate_fd >> 8) & 0xFF);
    resp[8] = (uint8_t)((g_baudrate_fd >> 16) & 0xFF);
    resp[9] = (uint8_t)((g_baudrate_fd >> 24) & 0xFF);
    send_response(CAN_OP_CONFIG, st == status_success ? CAN_ST_OK : CAN_ST_ERR, resp, sizeof(resp));
}

/* CAN_OP_STATUS: tx_err(1)|rx_err(1)|activity(1)|tx_cnt(4 LE)|
 *                rx_cnt(4 LE)|drop(4 LE) */
static void handle_status(void)
{
    mcan_error_count_t ec;
    mcan_protocol_status_t ps;
    mcan_get_error_counter(CAN_BASE, &ec);
    mcan_get_protocol_status(CAN_BASE, &ps);

    uint8_t resp[23];
    resp[0] = ec.transmit_error_count;
    resp[1] = ec.receive_error_count;
    resp[2] = (uint8_t)ps.activity;
    resp[3] = (uint8_t)(g_tx_cnt & 0xFF);
    resp[4] = (uint8_t)((g_tx_cnt >> 8) & 0xFF);
    resp[5] = (uint8_t)((g_tx_cnt >> 16) & 0xFF);
    resp[6] = (uint8_t)((g_tx_cnt >> 24) & 0xFF);
    resp[7] = (uint8_t)(g_rx_cnt & 0xFF);
    resp[8] = (uint8_t)((g_rx_cnt >> 8) & 0xFF);
    resp[9] = (uint8_t)((g_rx_cnt >> 16) & 0xFF);
    resp[10] = (uint8_t)((g_rx_cnt >> 24) & 0xFF);
    resp[11] = (uint8_t)(g_txq_drop & 0xFF);
    resp[12] = (uint8_t)((g_txq_drop >> 8) & 0xFF);
    resp[13] = (uint8_t)((g_txq_drop >> 16) & 0xFF);
    resp[14] = (uint8_t)((g_txq_drop >> 24) & 0xFF);

    /* Diagnostics appended later (older hosts read only the first 15 bytes):
     * tx_done = frames that really left the TX FIFO, rx_lost = RX FIFO overruns.
     *
     * TXBRP has one bit per TX buffer and a bit stays set while that frame is
     * still waiting for the bus, so "submitted - pending" is an exact
     * not-sent-yet correction for normal/monitored traffic.
     *
     * In listen-only mode the controller cannot transmit at all: hardware
     * clears the request bits without a frame ever leaving, so TXBRP would
     * make every request look "sent". There the counter is simply frozen
     * (monochrome, never incremented) - nothing can be transmitted. */
    if (g_mode != mcan_mode_listen_only) {
        uint32_t tx_pending = (uint32_t)__builtin_popcount(CAN_BASE->TXBRP);
        uint32_t done_now = (g_tx_cnt >= tx_pending) ? (g_tx_cnt - tx_pending) : 0U;
        if (done_now > g_tx_done) {
            g_tx_done = done_now; /* monotonic: never go backwards on a glitch */
        }
    }
    resp[15] = (uint8_t)(g_tx_done & 0xFF);
    resp[16] = (uint8_t)((g_tx_done >> 8) & 0xFF);
    resp[17] = (uint8_t)((g_tx_done >> 16) & 0xFF);
    resp[18] = (uint8_t)((g_tx_done >> 24) & 0xFF);
    resp[19] = (uint8_t)(g_rx_lost & 0xFF);
    resp[20] = (uint8_t)((g_rx_lost >> 8) & 0xFF);
    resp[21] = (uint8_t)((g_rx_lost >> 16) & 0xFF);
    resp[22] = (uint8_t)((g_rx_lost >> 24) & 0xFF);
    send_response(CAN_OP_STATUS, CAN_ST_OK, resp, sizeof(resp));
}

/* ==================== CAN hardware init (called by main) ==================== */
void can_hw_init(void)
{
    mcan_msg_buf_attr_t attr;
    attr.ram_base = (uint32_t)mcan_msg_buf;
    attr.ram_size = sizeof(mcan_msg_buf);
    if (mcan_set_msg_buf_attr(CAN_BASE, &attr) != status_success) {
        printf("mcan msg buf setup FAIL (continue)\n");
        return;
    }
    board_init_can(CAN_BASE); /* PY04/PY05 = MCAN3_RXD/TXD */
    g_can_src_clk_freq = board_init_can_clock(CAN_BASE);

    /* Microsecond timebase for RX/event timestamps (CPU cycle counter) */
    {
        uint32_t cpu_hz = clock_get_frequency(clock_cpu0);
        g_cyc_per_us = cpu_hz / 1000000U;
    }

    mcan_config_t can_config;
    mcan_get_default_config(CAN_BASE, &can_config);
    can_config.baudrate = g_baudrate;
    can_config.mode = g_mode; /* normal by default */
    if (mcan_init(CAN_BASE, &can_config, g_can_src_clk_freq) != status_success) {
        printf("mcan init FAIL (continue)\n");
        return;
    }
    mcan_enable_interrupts(CAN_BASE, CAN_IRQ_BITS);
    intc_m_enable_irq_with_priority(BOARD_APP_CAN_IRQn, 1);
    printf("can hw init OK (mode=%d baud=%uHz, ts=%u cycles/us)\n",
           (int)g_mode, g_baudrate, (unsigned)g_cyc_per_us);
}

/* ==================== Tasks ==================== */
/* can_task: parse USB commands and dispatch */
void can_task(void *pvParameters)
{
    (void)pvParameters;
    while (1) {
        if (xSemaphoreTake(can_cmd_sem, pdMS_TO_TICKS(20)) == pdTRUE) {
            uint32_t len = (uint32_t)can_tun_buf[2] | ((uint32_t)can_tun_buf[3] << 8);
            if (can_tun_buf[0] != TUN_ID_CAN) {
                continue;
            }
            switch (can_tun_buf[1]) {
                case CAN_OP_TX:     handle_tx(len);     break;
                case CAN_OP_CONFIG: handle_config(len); break;
                case CAN_OP_STATUS: handle_status();    break;
                default:
                    send_response(can_tun_buf[1], CAN_ST_ERR, NULL, 0);
                    break;
            }
        }
    }
}

/* usb_tx_task: take frames from the TX queue -> send via the CAN IN
 * endpoint (one at a time, wait for completion) */
void usb_tx_task(void *pvParameters)
{
    (void)pvParameters;
    can_tx_item_t item;
    while (1) {
        if (xQueueReceive(usb_tx_queue, &item, portMAX_DELAY) == pdTRUE) {
            usb_ep_start_write(EP_CAN_IN, item.data, item.len);
            xSemaphoreTake(can_in_sem, pdMS_TO_TICKS(1000)); /* wait IN complete (usb_ep.c callback) */
        }
    }
}
