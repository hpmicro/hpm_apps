/**
 * @file tun_pwm.c
 * @brief Independent hardware PWM channel configuration.
 */

/*
 * usb6in1_converter PWM tunnel
 *
 * - USB endpoints/buffers/semaphores are centralized in usb_ep.c
 *   (EP_PWM_OUT 0x05 / EP_PWM_IN 0x85).
 * - PA26/PA27 are permanently owned by PWM (P2/P3); SPI uses SPI2, so no
 *   pin arbitration is needed.
 *
 * Data flow: USB OUT -> pwm_tun_buf + pwm_cmd_sem -> pwm_task parses
 *            |- CONFIG    -> configure a channel (freq/duty/invert/enable),
 *            |              response reads back the effective config
 *            |- SET_DUTY  -> change duty on the fly (immediate)
 *            `- STATUS    -> read back all channels + PWM clock
 */

#include "FreeRTOS.h"
#include "task.h"
#include "semphr.h"
#include <stdio.h>
#include <string.h>
#include "board.h"
#include "hpm_clock_drv.h"
#include "hpm_pwm_drv.h"
#include "hpm_ioc_regs.h"
#include "hpm_iomux.h"
#include "usb_desc.h"
#include "tun_proto.h"

#define PWM_BASE BOARD_APP_PWM   /* HPM_PWM0 */
#define PWM_CLK  BOARD_APP_PWM_CLOCK_NAME /* clock_mot0 */

/* ==================== Handoff symbols from usb_ep.c ==================== */
extern SemaphoreHandle_t pwm_cmd_sem;
extern SemaphoreHandle_t pwm_in_sem;
extern uint8_t pwm_tun_buf[];
void usb_ep_start_write(uint8_t ep, uint8_t *data, uint32_t len);

/* ==================== PWM channel context ==================== */
typedef struct {
    bool     inited;
    bool     enabled;
    uint8_t  ch;      /* 0=P2, 1=P3 ... */
    uint8_t  cmp_idx; /* = ch (one CMP per channel) */
    PWM_Type *base;   /* PWM instance of the channel: ch0=PWM0, ch1=PWM1
                       * (independent counters, independent frequencies) */
    uint32_t freq;
    uint8_t  duty;
    bool     invert;
} pwm_ch_ctx_t;

static pwm_ch_ctx_t g_ch[PWM_CH_MAX];
static uint32_t g_pwm_clk;   /* clock_mot0: input clock shared by all PWM instances */

static uint8_t ch_to_pwm_index(uint8_t ch) { return (uint8_t)(ch + 2U); }

/* Channel -> PWM instance: each channel has an independent counter, so
 * frequencies do not interfere with each other */
static PWM_Type *ch_to_base(uint8_t ch)
{
    switch (ch) {
        case 0:  return HPM_PWM0; /* P2 = PA26 */
        case 1:  return HPM_PWM1; /* P3 = PA27 */
        default: return NULL;
    }
}

/* ==================== PWM low-level operations ==================== */
static hpm_stat_t calc_reload(uint32_t freq, uint32_t *reload)
{
    if (freq == 0) {
        return status_invalid_argument;
    }
    uint32_t r = g_pwm_clk / freq;
    if ((r == 0) || (r > 0xFFFFFFUL)) {
        return status_invalid_argument;
    }
    *reload = r - 1U;
    return status_success;
}

static hpm_stat_t pwm_ch_rebuild(pwm_ch_ctx_t *c)
{
    uint32_t reload;
    if (calc_reload(c->freq, &reload) != status_success) {
        return status_invalid_argument;
    }
    PWM_Type *base = c->base;

    pwm_stop_counter(base);
    pwm_set_reload(base, 0, reload);
    pwm_set_start_count(base, 0, 0);

    pwm_config_t pwm_config;
    pwm_get_default_pwm_config(base, &pwm_config);
    pwm_config.enable_output = c->enabled;
    pwm_config.invert_output = c->invert;
    pwm_config.dead_zone_in_half_cycle = 0;

    pwm_cmp_config_t cmp;
    memset(&cmp, 0, sizeof(cmp));
    cmp.mode = pwm_cmp_mode_output_compare;
    cmp.cmp = reload + 1;
    cmp.update_trigger = pwm_shadow_register_update_on_modify;

    if (pwm_setup_waveform(base, ch_to_pwm_index(c->ch), &pwm_config,
                           c->cmp_idx, &cmp, 1) != status_success) {
        return status_fail;
    }
    pwm_update_duty_edge_aligned(base, c->cmp_idx, c->duty);

    pwm_start_counter(base);
    pwm_issue_shadow_register_lock_event(base);
    return status_success;
}

static hpm_stat_t pwm_ch_configure(uint8_t ch, uint32_t freq, uint8_t duty, bool invert, bool enable)
{
    if (ch >= PWM_CH_MAX) {
        return status_invalid_argument;
    }
    if (duty > 100) {
        return status_invalid_argument;
    }

    PWM_Type *base = ch_to_base(ch);
    if (base == NULL) {
        return status_invalid_argument; /* no PWM instance routed to this channel */
    }
    pwm_ch_ctx_t *c = &g_ch[ch];
    c->ch = ch;
    c->cmp_idx = ch;
    c->base = base;
    c->freq = freq;
    c->duty = duty;
    c->invert = invert;
    c->enabled = enable;
    c->inited = true;

    return pwm_ch_rebuild(c);
}

static hpm_stat_t pwm_ch_set_duty(uint8_t ch, uint8_t duty)
{
    if ((ch >= PWM_CH_MAX) || !g_ch[ch].inited) {
        return status_invalid_argument;
    }
    if (duty > 100) {
        return status_invalid_argument;
    }
    g_ch[ch].duty = duty;
    return pwm_update_duty_edge_aligned(g_ch[ch].base, g_ch[ch].cmp_idx, duty);
}

/* ==================== PWM hardware init (called by main: clock, pins,
 *                        and context) ==================== */
void pwm_hw_init(void)
{
    g_pwm_clk = clock_get_frequency(PWM_CLK);
    pwm_pins_init(); /* PA26/PA27 stay on PWM permanently */
    printf("pwm clock = %u Hz\n", g_pwm_clk);
}

/* ==================== Send response frame ==================== */
static void pwm_send_resp(uint8_t op, uint8_t status, const uint8_t *payload, uint32_t plen)
{
    uint8_t buf[TUN_RESP_HEADER_LEN + PWM_STATUS_FIXED_LEN + PWM_CH_MAX * PWM_STATUS_PER_CH];
    buf[0] = TUN_ID_PWM;
    buf[1] = op;
    buf[2] = status;
    buf[3] = (uint8_t)(plen & 0xFF);
    buf[4] = (uint8_t)((plen >> 8) & 0xFF);
    if ((plen > 0) && (payload != NULL)) {
        memcpy(&buf[TUN_RESP_HEADER_LEN], payload, plen);
    }
    usb_ep_start_write(EP_PWM_IN, buf, TUN_RESP_HEADER_LEN + plen);
    xSemaphoreTake(pwm_in_sem, pdMS_TO_TICKS(1000));
}

/* ==================== Command handlers ==================== */
static void handle_config(uint32_t len)
{
    uint8_t *p = &pwm_tun_buf[TUN_HEADER_LEN];
    if (len < PWM_CONFIG_PAYLOAD_LEN) {
        pwm_send_resp(PWM_OP_CONFIG, PWM_ST_ERR, NULL, 0);
        return;
    }
    uint8_t ch = p[0];
    uint32_t freq = (uint32_t)p[1] | ((uint32_t)p[2] << 8) | ((uint32_t)p[3] << 16) | ((uint32_t)p[4] << 24);
    uint8_t duty = p[5];
    bool invert = (p[6] != 0);
    bool enable = (p[7] != 0);

    hpm_stat_t st = pwm_ch_configure(ch, freq, duty, invert, enable);
    if (st != status_success) {
        pwm_send_resp(PWM_OP_CONFIG, PWM_ST_ERR, NULL, 0);
        return;
    }

    uint8_t resp[PWM_CONFIG_RESP_LEN];
    pwm_ch_ctx_t *c = &g_ch[ch];
    resp[0] = c->ch;
    resp[1] = (uint8_t)(c->freq & 0xFF);
    resp[2] = (uint8_t)((c->freq >> 8) & 0xFF);
    resp[3] = (uint8_t)((c->freq >> 16) & 0xFF);
    resp[4] = (uint8_t)((c->freq >> 24) & 0xFF);
    resp[5] = c->duty;
    resp[6] = c->invert ? 1 : 0;
    resp[7] = c->enabled ? 1 : 0;
    pwm_send_resp(PWM_OP_CONFIG, PWM_ST_OK, resp, sizeof(resp));
}

static void handle_set_duty(uint32_t len)
{
    uint8_t *p = &pwm_tun_buf[TUN_HEADER_LEN];
    if (len < PWM_SET_DUTY_LEN) {
        pwm_send_resp(PWM_OP_SET_DUTY, PWM_ST_ERR, NULL, 0);
        return;
    }
    uint8_t ch = p[0];
    uint8_t duty = p[1];

    hpm_stat_t st = pwm_ch_set_duty(ch, duty);
    if (st != status_success) {
        pwm_send_resp(PWM_OP_SET_DUTY, PWM_ST_ERR, NULL, 0);
        return;
    }

    uint8_t resp[2];
    resp[0] = ch;
    resp[1] = g_ch[ch].duty;
    pwm_send_resp(PWM_OP_SET_DUTY, PWM_ST_OK, resp, sizeof(resp));
}

static void handle_status(void)
{
    uint8_t resp[PWM_STATUS_FIXED_LEN + PWM_CH_MAX * PWM_STATUS_PER_CH];
    uint8_t n = 0;
    resp[0] = (uint8_t)(g_pwm_clk & 0xFF);
    resp[1] = (uint8_t)((g_pwm_clk >> 8) & 0xFF);
    resp[2] = (uint8_t)((g_pwm_clk >> 16) & 0xFF);
    resp[3] = (uint8_t)((g_pwm_clk >> 24) & 0xFF);
    resp[4] = 0;

    for (int i = 0; i < PWM_CH_MAX; i++) {
        if (!g_ch[i].inited) {
            continue;
        }
        pwm_ch_ctx_t *c = &g_ch[i];
        uint8_t *q = &resp[PWM_STATUS_FIXED_LEN + n * PWM_STATUS_PER_CH];
        q[0] = c->ch;
        q[1] = c->enabled ? 1 : 0;
        uint32_t f = c->freq; /* per-channel independent frequency (dual instances) */
        q[2] = (uint8_t)(f & 0xFF);
        q[3] = (uint8_t)((f >> 8) & 0xFF);
        q[4] = (uint8_t)((f >> 16) & 0xFF);
        q[5] = (uint8_t)((f >> 24) & 0xFF);
        q[6] = c->duty;
        q[7] = c->invert ? 1 : 0;
        n++;
    }
    resp[4] = n;
    pwm_send_resp(PWM_OP_STATUS, PWM_ST_OK, resp, PWM_STATUS_FIXED_LEN + n * PWM_STATUS_PER_CH);
}

/* ==================== PWM tunnel task ==================== */
void pwm_task(void *pvParameters)
{
    (void)pvParameters;

    while (1) {
        if (xSemaphoreTake(pwm_cmd_sem, pdMS_TO_TICKS(20)) == pdTRUE) {
            uint32_t len = (uint32_t)pwm_tun_buf[2] | ((uint32_t)pwm_tun_buf[3] << 8);
            if (pwm_tun_buf[0] != TUN_ID_PWM) {
                continue;
            }
            switch (pwm_tun_buf[1]) {
                case PWM_OP_CONFIG:   handle_config(len);   break;
                case PWM_OP_SET_DUTY: handle_set_duty(len); break;
                case PWM_OP_STATUS:   handle_status();      break;
                default:
                    break;
            }
        }
    }
}

/* ==================== PWM pin init (P2=PA26->PWM0_P_2(ALT16),
 *                        P3=PA27->PWM1_P_3(ALT17)) ==================== */
/* Two independent instances with independent frequencies. */
void pwm_pins_init(void)
{
    HPM_IOC->PAD[IOC_PAD_PA26].FUNC_CTL = IOC_PA26_FUNC_CTL_PWM0_P_2;
    HPM_IOC->PAD[IOC_PAD_PA27].FUNC_CTL = IOC_PA27_FUNC_CTL_PWM1_P_3;
}
