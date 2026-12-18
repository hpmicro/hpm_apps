/**
 * @file tun_gpio.c
 * @brief GPIO control and device diagnostics commands.
 */

/*
 * usb6in1_converter GPIO tunnel (3 pins)
 *
 * Pin selection: PA12 / PA10 / PA31 (Raspberry-Pi header GPIO0/GPIO1/
 * GPIO2 = P1[11]/P1[12]/P1[13]). These 3 pins are also connected to the
 * motor-interface nets QEL_Z/QEL_A/PWM_UL (with on-board pull-up/filter),
 * so the PAD_CTL must use strong drive (DS=7) to reliably output low.
 *
 * Protocol (TUN_ID_GPIO=0x05, sync request-response):
 *   DIR   : mask(1B)|dir(1B); dir bit=1 output, 0 input -> resp reads back dir
 *   SET   : mask(1B)|val(1B); affects only masked bits (output pins) ->
 *           resp reads back the output latch
 *   GET   : no param -> resp level(1B) (bit0=P0, bit1=P1, bit2=P2)
 *   STATUS: no param -> resp n(1B)|dir(1B)|level(1B)
 *
 * Data flow: USB OUT -> gpio_tun_buf + gpio_cmd_sem -> gpio_task executes
 * -> response via EP_GPIO_IN.
 */

#include "FreeRTOS.h"
#include "task.h"
#include "semphr.h"
#include <stdio.h>
#include <string.h>
#include "board.h"
#include "hpm_gpio_drv.h"
#include "hpm_ioc_regs.h"
#include "usb_desc.h"
#include "tun_proto.h"
#include "uart_dma.h"

#define TUN_RESP_HEADER_LEN 5
#define TUN_RESP_BUF_SIZE (TUN_RESP_HEADER_LEN + 24)

#define GPIO_CTRL  HPM_GPIO0
#define GPIO_PORT  GPIO_DI_GPIOA /* port A */

/* Pin table: index -> (chip pin number, IOC pad, IOC GPIO function) */
static const uint8_t gpio_pins[GPIO_NUM_PINS] = {12, 10, 31}; /* PA12 / PA10 / PA31 */
static const uint32_t gpio_pads[GPIO_NUM_PINS] = {IOC_PAD_PA12, IOC_PAD_PA10, IOC_PAD_PA31};
static const uint32_t gpio_funcs[GPIO_NUM_PINS] = {
    IOC_PA12_FUNC_CTL_GPIO_A_12,
    IOC_PA10_FUNC_CTL_GPIO_A_10,
    IOC_PA31_FUNC_CTL_GPIO_A_31,
};

/* Strong push-pull PAD_CTL: DS=7 max drive + SR + SPD, no pull, push-pull */
#define GPIO_PAD_CTL_STRONG (IOC_PAD_PAD_CTL_DS_SET(7) | IOC_PAD_PAD_CTL_SR_SET(1) | IOC_PAD_PAD_CTL_SPD_SET(3))

static uint8_t gpio_dir = 0;  /* bit=1 output */
static uint8_t gpio_out = 0;  /* output latch */

ATTR_PLACE_AT_NONCACHEABLE uint8_t gpio_resp_buf[TUN_RESP_BUF_SIZE];

/* ==================== Handoff symbols from usb_ep.c ==================== */
extern SemaphoreHandle_t gpio_cmd_sem;
extern SemaphoreHandle_t gpio_in_sem;
extern uint8_t gpio_tun_buf[];
void usb_ep_start_write(uint8_t ep, uint8_t *data, uint32_t len);

/* ==================== Send one response frame (wait for IN complete) ==================== */
static void gpio_send_resp(uint8_t id, uint8_t op, uint8_t status, const uint8_t *payload, uint32_t plen)
{
    gpio_resp_buf[0] = id;
    gpio_resp_buf[1] = op;
    gpio_resp_buf[2] = status;
    gpio_resp_buf[3] = (uint8_t)(plen & 0xFF);
    gpio_resp_buf[4] = (uint8_t)((plen >> 8) & 0xFF);
    if ((plen > 0) && (payload != NULL)) {
        memcpy(&gpio_resp_buf[TUN_RESP_HEADER_LEN], payload, plen);
    }
    usb_ep_start_write(EP_GPIO_IN, gpio_resp_buf, TUN_RESP_HEADER_LEN + plen);
    xSemaphoreTake(gpio_in_sem, pdMS_TO_TICKS(1000));
}

/* ==================== GPIO hardware init (called by main) ==================== */
void gpio_hw_init(void)
{
    /* Explicitly set GPIO function + strong-drive PAD_CTL; initialize all
     * pins as inputs to avoid accidental driving on power-up.
     * Key: FUNC_CTL must set LOOP_BACK=1 (force input on) - the HPM5300
     * IOC disables the input buffer in output mode by default; without it
     * the DI register cannot read the pin level (reads a floating value). */
    for (uint32_t i = 0; i < GPIO_NUM_PINS; i++) {
        HPM_IOC->PAD[gpio_pads[i]].FUNC_CTL =
            gpio_funcs[i] | IOC_PAD_FUNC_CTL_LOOP_BACK_SET(1);
        HPM_IOC->PAD[gpio_pads[i]].PAD_CTL = GPIO_PAD_CTL_STRONG;
        gpio_set_pin_input(GPIO_CTRL, GPIO_PORT, gpio_pins[i]);
    }
    printf("gpio hw init OK (3 pins: PA12/PA10/PA31, strong drive)\n");
}

/* ==================== Read back current levels ==================== */
static uint8_t gpio_read_levels(void)
{
    uint8_t level = 0;
    /* Read the DI register directly (avoids the 1<<31 UB in the SDK
     * gpio_read_pin helper) */
    uint32_t di = GPIO_CTRL->DI[GPIO_PORT].VALUE;
    for (uint32_t i = 0; i < GPIO_NUM_PINS; i++) {
        if (di & (1UL << gpio_pins[i])) {
            level |= (uint8_t)(1u << i);
        }
    }
    return level;
}

/* ==================== Command handlers ==================== */
static void handle_dir(void)
{
    uint8_t mask = gpio_tun_buf[TUN_HEADER_LEN];
    uint8_t dir  = gpio_tun_buf[TUN_HEADER_LEN + 1];

    if (mask == 0) {
        gpio_send_resp(TUN_ID_GPIO, GPIO_OP_DIR, GPIO_ST_ERR, NULL, 0);
        return;
    }
    for (uint32_t i = 0; i < GPIO_NUM_PINS; i++) {
        if (mask & (1u << i)) {
            if (dir & (1u << i)) {
                gpio_set_pin_output(GPIO_CTRL, GPIO_PORT, gpio_pins[i]);
                gpio_dir |= (uint8_t)(1u << i);
                /* Output the current latch level to avoid floating during
                 * the direction switch */
                gpio_write_pin(GPIO_CTRL, GPIO_PORT, gpio_pins[i], (gpio_out >> i) & 1u);
            } else {
                gpio_set_pin_input(GPIO_CTRL, GPIO_PORT, gpio_pins[i]);
                gpio_dir &= (uint8_t)~(1u << i);
            }
        }
    }
    gpio_send_resp(TUN_ID_GPIO, GPIO_OP_DIR, GPIO_ST_OK, &gpio_dir, 1);
}

static void handle_set(void)
{
    uint8_t mask = gpio_tun_buf[TUN_HEADER_LEN];
    uint8_t val  = gpio_tun_buf[TUN_HEADER_LEN + 1];

    if (mask == 0) {
        gpio_send_resp(TUN_ID_GPIO, GPIO_OP_SET, GPIO_ST_ERR, NULL, 0);
        return;
    }
    for (uint32_t i = 0; i < GPIO_NUM_PINS; i++) {
        if (mask & (1u << i)) {
            uint8_t hi = (val >> i) & 1u;
            if (hi) {
                gpio_out |= (uint8_t)(1u << i);
            } else {
                gpio_out &= (uint8_t)~(1u << i);
            }
            if (gpio_dir & (1u << i)) { /* only output pins actually drive */
                gpio_write_pin(GPIO_CTRL, GPIO_PORT, gpio_pins[i], hi);
            }
        }
    }
    /* Short delay (~1ms) for the external load to settle before reading
     * back, avoiding capacitive-transient misreads */
    vTaskDelay(pdMS_TO_TICKS(1));
    gpio_send_resp(TUN_ID_GPIO, GPIO_OP_SET, GPIO_ST_OK, &gpio_out, 1);
}

static void handle_get(void)
{
    uint8_t level = gpio_read_levels();
    gpio_send_resp(TUN_ID_GPIO, GPIO_OP_GET, GPIO_ST_OK, &level, 1);
}

static void handle_status(void)
{
    uint8_t resp[3];
    resp[0] = GPIO_NUM_PINS;
    resp[1] = gpio_dir;
    resp[2] = gpio_read_levels();
    gpio_send_resp(TUN_ID_GPIO, GPIO_OP_STATUS, GPIO_ST_OK, resp, sizeof(resp));
}

/* ==================== SYS channel: device diagnostics ====================
 * Rides on the GPIO endpoints (see tun_proto.h) because the UART tunnel is a
 * plain CDC pipe without a frame protocol to report its counters in.
 */
static void sys_handle(uint8_t op)
{
    const uart_stats_t *st;

    if (op == SYS_OP_CLEAR) {
        uart_clear_stats();
        gpio_send_resp(TUN_ID_SYS, SYS_OP_CLEAR, SYS_ST_OK, NULL, 0);
        return;
    }
    if (op != SYS_OP_STATS) {
        gpio_send_resp(TUN_ID_SYS, op, SYS_ST_ERR, NULL, 0);
        return;
    }

    st = uart_get_stats();
    {
        uint8_t pl[SYS_STATS_LEN];

        pl[0]  = (uint8_t)(st->rx_bytes & 0xFF);
        pl[1]  = (uint8_t)((st->rx_bytes >> 8) & 0xFF);
        pl[2]  = (uint8_t)((st->rx_bytes >> 16) & 0xFF);
        pl[3]  = (uint8_t)((st->rx_bytes >> 24) & 0xFF);
        pl[4]  = (uint8_t)(st->rx_overrun & 0xFF);
        pl[5]  = (uint8_t)((st->rx_overrun >> 8) & 0xFF);
        pl[6]  = (uint8_t)((st->rx_overrun >> 16) & 0xFF);
        pl[7]  = (uint8_t)((st->rx_overrun >> 24) & 0xFF);
        pl[8]  = (uint8_t)(st->rx_stall & 0xFF);
        pl[9]  = (uint8_t)((st->rx_stall >> 8) & 0xFF);
        pl[10] = (uint8_t)((st->rx_stall >> 16) & 0xFF);
        pl[11] = (uint8_t)((st->rx_stall >> 24) & 0xFF);
        pl[12] = (uint8_t)(st->rx_high_water & 0xFF);
        pl[13] = (uint8_t)((st->rx_high_water >> 8) & 0xFF);
        pl[14] = (uint8_t)((st->rx_high_water >> 16) & 0xFF);
        pl[15] = (uint8_t)((st->rx_high_water >> 24) & 0xFF);

        gpio_send_resp(TUN_ID_SYS, SYS_OP_STATS, SYS_ST_OK, pl, sizeof(pl));
    }
}

/* ==================== GPIO tunnel task ==================== */
void gpio_task(void *pvParameters)
{
    (void)pvParameters;

    while (1) {
        if (xSemaphoreTake(gpio_cmd_sem, pdMS_TO_TICKS(20)) == pdTRUE) {
            uint8_t id = gpio_tun_buf[0];
            if (id == TUN_ID_SYS) {
                sys_handle(gpio_tun_buf[1]);
                continue;
            }
            if (id != TUN_ID_GPIO) {
                continue;
            }
            switch (gpio_tun_buf[1]) {
                case GPIO_OP_DIR:
                    handle_dir();
                    break;
                case GPIO_OP_SET:
                    handle_set();
                    break;
                case GPIO_OP_GET:
                    handle_get();
                    break;
                case GPIO_OP_STATUS:
                    handle_status();
                    break;
                default:
                    break;
            }
        }
    }
}
