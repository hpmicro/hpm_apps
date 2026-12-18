/**
 * @file tun_proto.h
 * @brief Command, response and event constants shared by USB tunnels.
 */

/*
 * usb6in1_converter unified protocol header (tun_proto.h)
 *
 * Frame format:
 *   Command: 4-byte header [TUN_ID][op][len_lo][len_hi] + payload
 *   Response: 5-byte header [TUN_ID][op][status][len_lo][len_hi] + payload
 *
 * Tunnel IDs are globally unique:
 *   SPI=0x01, CAN=0x02, PWM=0x03, I2C=0x04, GPIO=0x05.
 *
 * Protocol changes must be reflected here and in the desktop application's
 * Rust proto modules. User-facing configuration is described in the README.
 */

#ifndef TUN_PROTO_H
#define TUN_PROTO_H

#include <stdint.h>

/* ==================== Tunnel IDs ==================== */
#define TUN_ID_SYS  0x00 /* device diagnostics; carried on the GPIO endpoints  */
#define TUN_ID_SPI  0x01
#define TUN_ID_CAN  0x02
#define TUN_ID_PWM  0x03
#define TUN_ID_I2C  0x04
#define TUN_ID_GPIO 0x05

/* ==================== Frame header ==================== */
#define TUN_HEADER_LEN      4
#define TUN_RESP_HEADER_LEN 5
#define TUN_MAX_PAYLOAD     512

/* ==================== SPI tunnel ==================== */
#define SPI_OP_XFER   0x01 /* Full-duplex data transfer                     */
#define SPI_OP_CONFIG 0x02 /* Reconfigure SCLK/CPOL/CPHA/bit order          */
#define SPI_OP_STATUS 0x03 /* Read current effective parameters             */
#define SPI_ST_OK     0x00
#define SPI_ST_ERR    0xFF

#define SPI_CFG_PAYLOAD_LEN 7  /* sclk(4B LE)|cpol|cpha|lsb_first */
#define SPI_PARAMS_LEN      8  /* sclk(4B LE)|cpol|cpha|lsb_first|bits (CONFIG resp) */
/* STATUS appends the diagnostics block; the first 8 bytes stay identical to
 * SPI_PARAMS_LEN so older hosts keep working. */
#define SPI_STATUS_RESP_LEN 20 /* params(8)|xfer_cnt(4)|timeout_cnt(2)|err_cnt(2)|bytes(4) */

/* ==================== PWM tunnel ==================== */
#define PWM_OP_CONFIG   0x01
#define PWM_OP_SET_DUTY 0x02
#define PWM_OP_STATUS   0x03

#define PWM_ST_OK  0x00
#define PWM_ST_ERR 0xFF

#define PWM_CH_MAX  6

#define PWM_CONFIG_PAYLOAD_LEN 8  /* ch|freq(4B LE)|duty|invert|enable */
#define PWM_CONFIG_RESP_LEN    8
#define PWM_STATUS_FIXED_LEN   5  /* pwm_clk(4B)|ch_cnt(1B) */
#define PWM_STATUS_PER_CH      8
#define PWM_SET_DUTY_LEN       2  /* ch|duty */

/* ==================== CAN tunnel ==================== */
#define CAN_OP_TX     0x01 /* Transmit one frame (PC -> board)          */
#define CAN_OP_RX     0x02 /* Receive notification (board -> PC, push)  */
#define CAN_OP_CONFIG 0x03 /* Configure: mode / baudrate / FD / FD data rate */
#define CAN_OP_STATUS 0x04 /* Status: error counters / bus state / stats */
#define CAN_OP_EVENT  0x05 /* Event push: overflow / bus-off / error state */

#define CAN_ST_OK  0x00
#define CAN_ST_ERR 0xFF

/* CAN_OP_EVENT payload: type(1)|code(1)|rsvd(2)|ts_us(4 LE)|value(4 LE) */
/* State events use code 0 for entered/active, 1 for exited/recovered. */
#define CAN_EVENT_PAYLOAD_LEN 12
#define CAN_EVT_RX_OVERFLOW 0x01 /* RX FIFO overrun; value = frames lost so far */
#define CAN_EVT_BUS_OFF     0x02 /* bus-off state change; value = tec<<8 | rec */
#define CAN_EVT_ERR_WARNING 0x03 /* error-warning state; value = tec<<8 | rec   */
#define CAN_EVT_ERR_PASSIVE 0x04 /* error-passive state; value = tec<<8 | rec   */

#define CAN_SUB_MODE     0x01 /* Set mode: param 1B (0=normal 1=loopback_int 3=listen_only; 2 reserved/removed) */
#define CAN_SUB_BAUDRATE 0x02 /* Set baudrate: param 4B LE */
#define CAN_SUB_GET      0x03 /* Get current config (no param, readback) */
#define CAN_SUB_CANFD    0x04 /* Enable/disable CAN FD: param 1B (0=off 1=on) */
#define CAN_SUB_DATA_BAUD 0x05 /* Set FD data-phase baudrate: param 4B LE */

/* PC -> board TX command: flags(1)|id(4 LE)|dlc(1)|data[] */
#define CAN_TX_PAYLOAD_FIXED 6
/* Board -> PC RX notification: flags(1)|id(4 LE)|dlc(1)|ts_us(4 LE)|data[].
 * ts_us is the frame arrival time in microseconds, sampled at the RX
 * interrupt (0 if no timebase); wraps every ~71 minutes. */
#define CAN_RX_PAYLOAD_FIXED 10
#define CAN_FD_MAX_DATA   64

#define CAN_FLAG_EXT_ID 0x01 /* Extended 29-bit ID */
#define CAN_FLAG_RTR    0x02 /* Remote frame */
#define CAN_FLAG_CANFD  0x04 /* CAN FD frame */
#define CAN_FLAG_BRS    0x08 /* Bit rate switch (FD only) */

/* CAN TX queue (firmware internal, not on-wire; TX responses, RX
 * notifications and event pushes share the IN endpoint through this queue) */
#define CAN_TXQ_DEPTH     32
#define CAN_TXQ_ITEM_SIZE (TUN_RESP_HEADER_LEN + CAN_RX_PAYLOAD_FIXED + CAN_FD_MAX_DATA + 4)

/* ==================== I2C tunnel (I2C0 master, register style) ==================== */
#define I2C_OP_READ   0x01 /* Register read: addr(1)|reg_len(1)|reg[reg_len]|rd_len(1) */
#define I2C_OP_WRITE  0x02 /* Register write: addr(1)|reg_len(1)|reg[reg_len]|data[rd_len] */
#define I2C_OP_SCAN   0x03 /* Bus scan: no param; resp addr[count] (count from frame len) */
#define I2C_OP_STATUS 0x04 /* Status: clk_khz(2 LE)|last_err(1) */

#define I2C_ST_OK   0x00
#define I2C_ST_ERR  0xFF
#define I2C_ST_NACK 0x01 /* Slave NACK (address/register not present) */

#define I2C_MAX_REG_LEN 4   /* Register address up to 4B (matches hpm_i2c addr_size) */
#define I2C_ADDR_7BIT   0   /* Command addr is 7-bit (R/W bit excluded) */
#define I2C_DEFAULT_KHZ 400
/* STATUS appends the diagnostics block; the first 3 bytes stay identical so
 * older hosts keep working. */
#define I2C_STATUS_RESP_LEN 16 /* clk_khz(2)|last_err(1)|rsvd(1)|ok(4)|nack(2)|timeout(2)|bytes(4) */

/* ==================== GPIO tunnel (3 pins: 0=PA12 1=PA10 2=PA31) ==================== */
#define GPIO_OP_DIR    0x01 /* Direction: mask(1)|dir(1); dir bit=1 output, 0 input */
#define GPIO_OP_SET    0x02 /* Output level: mask(1)|val(1) */
#define GPIO_OP_GET    0x03 /* Read back: no param; resp level(1) */
#define GPIO_OP_STATUS 0x04 /* Status: n(1)|dir(1)|level(1) */

#define GPIO_ST_OK  0x00
#define GPIO_ST_ERR 0xFF

#define GPIO_NUM_PINS 3
#define GPIO_BIT_P0   0x01 /* PA12 (P1[11]) */
#define GPIO_BIT_P1   0x02 /* PA10 (P1[12]) */
#define GPIO_BIT_P2   0x04 /* PA31 (P1[13]) */

/* ==================== SYS channel (device diagnostics) ====================
 * TUN_ID_SYS frames use the same [id][op][len] framing and are carried on the
 * GPIO interface endpoints (EP_GPIO_OUT / EP_GPIO_IN), so no extra interface
 * or endpoint is needed. The UART tunnel is a plain CDC pipe with no frame
 * protocol of its own, which is why its counters live here.
 *
 *   STATS : no param -> SYS_STATS_LEN bytes (see layout below)
 *   CLEAR : no param -> resets the counters, empty response
 */
#define SYS_OP_STATS 0x01
#define SYS_OP_CLEAR 0x02

#define SYS_ST_OK  0x00
#define SYS_ST_ERR 0xFF

#define SYS_STATS_LEN 16 /* rx_bytes(4)|rx_overrun(4)|rx_stall(4)|rx_high_water(4) */

#endif /* TUN_PROTO_H */
