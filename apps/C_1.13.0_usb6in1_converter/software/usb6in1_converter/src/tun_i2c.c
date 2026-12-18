/**
 * @file tun_i2c.c
 * @brief I2C master scanning and register transactions.
 */

/*
 * usb6in1_converter I2C tunnel (I2C0 master, register style)
 *
 * Protocol (TUN_ID_I2C=0x04, sync request-response, same architecture as
 * SPI):
 *   READ  : addr(1B 7-bit)|reg_len(1B)|reg[reg_len]|rd_len(1B)
 *           resp payload = data[rd_len]; reg_len=0 does a raw read
 *   WRITE : addr(1B 7-bit)|reg_len(1B)|reg[reg_len]|data...
 *   SCAN  : no param -> resp addr[count] (probe 0x03~0x77 for ACK)
 *   STATUS: no param -> resp clk_khz(2B LE)|last_err(1B)
 *
 * Peripheral: I2C0 = PY02(SCL)/PY03(SDA), 400kHz, blocking (polling) mode.
 * Data flow: USB OUT -> i2c_tun_buf + i2c_cmd_sem -> i2c_task executes ->
 * response via EP_I2C_IN.
 */

#include "FreeRTOS.h"
#include "task.h"
#include "semphr.h"
#include <stdio.h>
#include <string.h>
#include "board.h"
#include "hpm_i2c.h"
#include "usb_desc.h"
#include "tun_proto.h"

#define I2C_BASE      BOARD_APP_I2C_BASE
#define I2C_TIMEOUT_MS 50

#define TUN_RX_BUF_SIZE   2048
#define TUN_RESP_BUF_SIZE (TUN_RESP_HEADER_LEN + TUN_MAX_PAYLOAD + 8)

static hpm_i2c_context_t i2c_ctx;
static bool i2c_hw_ok = false;
static uint8_t i2c_last_err = 0;
static uint16_t i2c_clk_khz = 400;

/* Diagnostics (see I2C_STATUS_RESP_LEN): cumulative since boot, the host can
 * derive rate/error deltas by sampling twice. */
static uint32_t i2c_ok_cnt;
static uint16_t i2c_nack_cnt;
static uint16_t i2c_timeout_cnt;
static uint32_t i2c_bytes;

/* Non-cacheable buffers (accessed by DMA/controller directly) */
ATTR_PLACE_AT_NONCACHEABLE uint8_t i2c_data_buf[TUN_MAX_PAYLOAD];
ATTR_PLACE_AT_NONCACHEABLE uint8_t i2c_resp_buf[TUN_RESP_BUF_SIZE];

/* ==================== Handoff symbols from usb_ep.c ==================== */
extern SemaphoreHandle_t i2c_cmd_sem;
extern SemaphoreHandle_t i2c_in_sem;
extern uint8_t i2c_tun_buf[];
void usb_ep_start_write(uint8_t ep, uint8_t *data, uint32_t len);

/* ==================== Send one response frame (wait for IN complete) ==================== */
static void i2c_send_resp(uint8_t op, uint8_t status, const uint8_t *payload, uint32_t plen)
{
    i2c_resp_buf[0] = TUN_ID_I2C;
    i2c_resp_buf[1] = op;
    i2c_resp_buf[2] = status;
    i2c_resp_buf[3] = (uint8_t)(plen & 0xFF);
    i2c_resp_buf[4] = (uint8_t)((plen >> 8) & 0xFF);
    if ((plen > 0) && (payload != NULL)) {
        memcpy(&i2c_resp_buf[TUN_RESP_HEADER_LEN], payload, plen);
    }
    usb_ep_start_write(EP_I2C_IN, i2c_resp_buf, TUN_RESP_HEADER_LEN + plen);
    xSemaphoreTake(i2c_in_sem, pdMS_TO_TICKS(1000));
}

/* ==================== I2C hardware init (called by main) ==================== */
void i2c_hw_init(void)
{
    board_init_i2c_clock(I2C_BASE);
    init_i2c_pins(I2C_BASE);
    hpm_i2c_get_default_init_context(&i2c_ctx);
    i2c_ctx.base = I2C_BASE;
    i2c_ctx.init_config.speed = i2c_speed_400khz;
    if (hpm_i2c_initialize(&i2c_ctx) != status_success) {
        printf("i2c hw init FAIL (continue)\n");
        return;
    }
    i2c_hw_ok = true;
    i2c_clk_khz = I2C_DEFAULT_KHZ;
    printf("i2c hw init OK (400kHz)\n");
}

/* ==================== Command handlers ==================== */
/* Record one transaction's outcome for the diagnostics counters */
static void i2c_note_result(hpm_stat_t st, uint32_t nbytes)
{
    i2c_last_err = (uint8_t)st;
    if (st == status_success) {
        i2c_ok_cnt++;
        i2c_bytes += nbytes;
    } else if (st == status_timeout) {
        i2c_timeout_cnt++;
    } else {
        i2c_nack_cnt++; /* no ACK from the address/register */
    }
}

static void handle_read(void)
{
    /* addr|reg_len|reg[reg_len]|rd_len */
    uint32_t off = TUN_HEADER_LEN;
    uint8_t addr = i2c_tun_buf[off];
    uint8_t reg_len = i2c_tun_buf[off + 1];
    uint32_t rd_len;
    hpm_stat_t st;

    if ((reg_len > I2C_MAX_REG_LEN) || (off + 2 + reg_len + 1 > TUN_RX_BUF_SIZE)) {
        i2c_send_resp(I2C_OP_READ, I2C_ST_ERR, NULL, 0);
        return;
    }
    rd_len = i2c_tun_buf[off + 2 + reg_len];
    if (rd_len > TUN_MAX_PAYLOAD) {
        rd_len = TUN_MAX_PAYLOAD;
    }

    if (reg_len == 0) {
        st = hpm_i2c_master_read_blocking(&i2c_ctx, addr, i2c_data_buf, rd_len, I2C_TIMEOUT_MS);
    } else {
        uint32_t reg = 0;
        for (uint32_t i = 0; i < reg_len; i++) {
            reg |= (uint32_t)i2c_tun_buf[off + 2 + i] << (8 * i);
        }
        st = hpm_i2c_master_addr_read_blocking(&i2c_ctx, addr, reg, reg_len, i2c_data_buf, rd_len, I2C_TIMEOUT_MS);
    }
    i2c_note_result(st, rd_len);

    if (st != status_success) {
        printf("i2c read FAIL (addr=0x%02X st=%d)\n", addr, (int)st);
        i2c_send_resp(I2C_OP_READ, I2C_ST_NACK, NULL, 0);
        return;
    }
    i2c_send_resp(I2C_OP_READ, I2C_ST_OK, i2c_data_buf, rd_len);
}

static void handle_write(void)
{
    /* addr|reg_len|reg[reg_len]|data... */
    uint32_t off = TUN_HEADER_LEN;
    uint32_t len = (uint32_t)i2c_tun_buf[2] | ((uint32_t)i2c_tun_buf[3] << 8);
    uint8_t addr = i2c_tun_buf[off];
    uint8_t reg_len = i2c_tun_buf[off + 1];
    uint32_t data_len;
    hpm_stat_t st;

    if (reg_len > I2C_MAX_REG_LEN) {
        i2c_send_resp(I2C_OP_WRITE, I2C_ST_ERR, NULL, 0);
        return;
    }
    data_len = len - 2 - reg_len; /* strip addr/reg_len/reg */
    if (data_len > TUN_MAX_PAYLOAD) {
        data_len = TUN_MAX_PAYLOAD;
    }

    memcpy(i2c_data_buf, &i2c_tun_buf[off + 2 + reg_len], data_len);

    if (reg_len == 0) {
        st = hpm_i2c_master_write_blocking(&i2c_ctx, addr, i2c_data_buf, data_len, I2C_TIMEOUT_MS);
    } else {
        uint32_t reg = 0;
        for (uint32_t i = 0; i < reg_len; i++) {
            reg |= (uint32_t)i2c_tun_buf[off + 2 + i] << (8 * i);
        }
        st = hpm_i2c_master_addr_write_blocking(&i2c_ctx, addr, reg, reg_len, i2c_data_buf, data_len, I2C_TIMEOUT_MS);
    }
    i2c_note_result(st, data_len);

    if (st != status_success) {
        printf("i2c write FAIL (addr=0x%02X st=%d)\n", addr, (int)st);
        i2c_send_resp(I2C_OP_WRITE, I2C_ST_NACK, NULL, 0);
        return;
    }
    i2c_send_resp(I2C_OP_WRITE, I2C_ST_OK, NULL, 0);
}

static void handle_scan(void)
{
    uint8_t found[120];
    uint32_t count = 0;

    /*
     * Probe with a zero-length write: the controller issues START + ADDR,
     * and ADDRHIT (slave ACK) is the presence check. This is the shortest
     * possible transaction and avoids the extra data phase of a 1-byte
     * write, which would leave the bus in a bad state after NACKed probes.
     */
    for (uint32_t a = 0x03; a <= 0x77; a++) {
        if (hpm_i2c_master_write_blocking(&i2c_ctx, (uint16_t)a, NULL, 0, 5) == status_success) {
            found[count++] = (uint8_t)a;
        }
        /* give the bus a moment to settle after each probe */
        board_delay_ms(1);
    }
    printf("i2c scan: %u device(s) found\n", count);
    i2c_send_resp(I2C_OP_SCAN, I2C_ST_OK, found, count);
}

static void handle_status(void)
{
    uint8_t resp[I2C_STATUS_RESP_LEN];

    /* First 3 bytes are unchanged from the original ABI; the diagnostics
     * block after them is additive (older hosts simply ignore the tail). */
    resp[0] = (uint8_t)(i2c_clk_khz & 0xFF);
    resp[1] = (uint8_t)((i2c_clk_khz >> 8) & 0xFF);
    resp[2] = i2c_last_err;
    resp[3] = 0; /* reserved */

    resp[4]  = (uint8_t)(i2c_ok_cnt & 0xFF);
    resp[5]  = (uint8_t)((i2c_ok_cnt >> 8) & 0xFF);
    resp[6]  = (uint8_t)((i2c_ok_cnt >> 16) & 0xFF);
    resp[7]  = (uint8_t)((i2c_ok_cnt >> 24) & 0xFF);
    resp[8]  = (uint8_t)(i2c_nack_cnt & 0xFF);
    resp[9]  = (uint8_t)((i2c_nack_cnt >> 8) & 0xFF);
    resp[10] = (uint8_t)(i2c_timeout_cnt & 0xFF);
    resp[11] = (uint8_t)((i2c_timeout_cnt >> 8) & 0xFF);
    resp[12] = (uint8_t)(i2c_bytes & 0xFF);
    resp[13] = (uint8_t)((i2c_bytes >> 8) & 0xFF);
    resp[14] = (uint8_t)((i2c_bytes >> 16) & 0xFF);
    resp[15] = (uint8_t)((i2c_bytes >> 24) & 0xFF);

    i2c_send_resp(I2C_OP_STATUS, I2C_ST_OK, resp, sizeof(resp));
}

/* ==================== I2C tunnel task ==================== */
void i2c_task(void *pvParameters)
{
    (void)pvParameters;

    while (1) {
        if (xSemaphoreTake(i2c_cmd_sem, pdMS_TO_TICKS(20)) == pdTRUE) {
            uint8_t id = i2c_tun_buf[0];
            if (id != TUN_ID_I2C) {
                continue;
            }
            if (!i2c_hw_ok) {
                /* Never stay silent: a request without a response shows up on
                 * the host as a transport timeout and hides the real cause. */
                i2c_send_resp(i2c_tun_buf[1], I2C_ST_ERR, NULL, 0);
                continue;
            }
            switch (i2c_tun_buf[1]) {
                case I2C_OP_READ:
                    handle_read();
                    break;
                case I2C_OP_WRITE:
                    handle_write();
                    break;
                case I2C_OP_SCAN:
                    handle_scan();
                    break;
                case I2C_OP_STATUS:
                    handle_status();
                    break;
                default:
                    break;
            }
        }
    }
}
