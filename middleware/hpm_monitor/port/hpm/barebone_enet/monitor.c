/*
 * Copyright (c) 2022-2025 HPMicro
 *
 * SPDX-License-Identifier: BSD-3-Clause
 *
 * HPM Monitor — ENET (TCP) transport layer.
 *
 * Reuses the SDK's lwip_tcpecho sample code directly (common.h/common.c,
 * netconf.h/netconf.c, ethernetif.c, sys_arch.c) via CMake include paths.
 * Only the TCP server logic (accept/recv/send pump) is monitor-specific.
 */

#include <stdlib.h>
#include <stdio.h>
#include <stdbool.h>
#include <string.h>
#include "hpm_soc.h"
#include "hpm_clock_drv.h"
#include "hpm_l1c_drv.h"
#include "hpm_common.h"
#include "hpm_gptmr_drv.h"
#include "common.h"
#include "netconf.h"
#include "sys_arch.h"
#include "lwip.h"
#include "lwip/init.h"
#include "lwip/pbuf.h"
#include "lwip/tcp.h"
#include "monitor_log.h"
#include "monitor_task.h"
#include "monitor_profile.h"
#include "monitor.h"

/*---------------------------------------------------------------------*
 * TCP state
 *---------------------------------------------------------------------*/
static struct tcp_pcb *s_pcb = NULL;
static bool s_send_done = true;

/* Max bytes per tcp_write call (larger frames are resumed by the send pump).
 * With LWIP_NETIF_TX_SINGLE_PBUF=1 and MEM_ALIGNMENT=64 every TCP segment costs
 * a full-MSS PBUF_RAM (1600 B), so capping a single request at 2*MSS keeps it at
 * 2 pbufs and avoids a long ERR_MEM stall (which stops the send pump and leaves
 * the sampling DMA un-armed). */
#define ENET_TCP_PUMP_BUDGET (2U * (uint32_t)TCP_MSS)

typedef struct {
    const uint8_t *data;
    uint32_t       len;
    uint32_t       offset;
    bool           active;
} enet_tcp_send_ctx_t;

static enet_tcp_send_ctx_t s_tx = {0};
static uint8_t s_rx_buf[MONITOR_PROFILE_MAXSIZE * 2];
static uint32_t s_rx_len;

typedef void (*enet_timer_cb_t)(void);
static enet_timer_cb_t s_timer_cb;

/*---------------------------------------------------------------------*
 * TCP callbacks
 *---------------------------------------------------------------------*/
static void monitor_tcp_consume_rx(uint32_t len)
{
    if (len >= s_rx_len) {
        s_rx_len = 0;
        return;
    }
    memmove(s_rx_buf, s_rx_buf + len, s_rx_len - len);
    s_rx_len -= len;
}

static void monitor_tcp_process_rx(void)
{
    while (s_rx_len > 0U) {
        uint32_t drop = 0;
        uint32_t expect = 0;
        int ret = monitor_task_input_process(s_rx_buf, s_rx_len, &drop, &expect);

        if (drop > 0U) {
            monitor_tcp_consume_rx(drop);
            continue;
        }

        if (ret == -3 && expect == 0U) {
            s_rx_len = 0;
        }
        break;
    }
}

static void monitor_tcp_append_rx(const uint8_t *data, uint32_t len)
{
    if (data == NULL || len == 0U)
        return;

    if (len > sizeof(s_rx_buf)) {
        s_rx_len = 0;
        data += len - sizeof(s_rx_buf);
        len = sizeof(s_rx_buf);
    }

    if (len > (sizeof(s_rx_buf) - s_rx_len)) {
        s_rx_len = 0;
    }

    memcpy(s_rx_buf + s_rx_len, data, len);
    s_rx_len += len;
    monitor_tcp_process_rx();
}

static err_t monitor_tcp_recv(void *arg, struct tcp_pcb *tpcb,
                               struct pbuf *p, err_t err)
{
    (void)arg;

    if (p != NULL) {
        struct pbuf *q;
        tcp_recved(tpcb, p->tot_len);
        for (q = p; q != NULL; q = q->next) {
            monitor_tcp_append_rx((const uint8_t *)q->payload, q->len);
        }
        pbuf_free(p);
    } else if (err == ERR_OK) {
        s_pcb = NULL;
        s_tx.active = false;
        s_tx.data = NULL;
        s_rx_len = 0;
        s_send_done = true;
        return tcp_close(tpcb);
    }
    return ERR_OK;
}

static err_t monitor_tcp_accept(void *arg, struct tcp_pcb *newpcb, err_t err)
{
    (void)arg; (void)err;
    tcp_recv(newpcb, monitor_tcp_recv);
    s_pcb = newpcb;
    s_tx.active = false;
    s_tx.data = NULL;
    s_rx_len = 0;
    s_send_done = true;
    return ERR_OK;
}

/*---------------------------------------------------------------------*
 * TCP send pump
 *---------------------------------------------------------------------*/
static void enet_tcp_send_fail(void)
{
    if (s_pcb != NULL) { tcp_close(s_pcb); s_pcb = NULL; }
    s_tx.active = false;
    s_tx.data = NULL;
    s_tx.len = 0;
    s_tx.offset = 0;
    s_send_done = true;
}

static err_t enet_tcp_try_write_chunk(void)
{
    uint32_t budget = ENET_TCP_PUMP_BUDGET;
    if (!s_tx.active || s_pcb == NULL) return ERR_OK;

    while (s_tx.offset < s_tx.len && budget > 0U) {
        uint32_t space = tcp_sndbuf(s_pcb);
        if (space == 0U) { tcp_output(s_pcb); return ERR_MEM; }

        uint32_t remain = s_tx.len - s_tx.offset;
        uint16_t chunk = (remain > space) ? (uint16_t)space : (uint16_t)remain;
        if (chunk > budget) chunk = (uint16_t)budget;

        err_t ret = tcp_write(s_pcb, s_tx.data + s_tx.offset, chunk, TCP_WRITE_FLAG_COPY);
        if (ret == ERR_OK) { s_tx.offset += chunk; budget -= chunk; continue; }
        if (ret == ERR_MEM) { tcp_output(s_pcb); return ERR_MEM; }
        return ret;
    }

    if (s_tx.offset >= s_tx.len) {
        tcp_output(s_pcb);
        s_tx.active = false;
        s_tx.data = NULL;
        s_send_done = true;
    }
    return ERR_OK;
}

static void enet_tcp_send_pump(void)
{
    if (!s_tx.active) return;
    err_t ret = enet_tcp_try_write_chunk();
    if (ret != ERR_OK && ret != ERR_MEM) enet_tcp_send_fail();
}

static int enet_tcp_block_output(uint8_t *buff, uint32_t len)
{
    if (s_pcb == NULL || buff == NULL || len == 0U) return -1;
    if (s_tx.active) return -1;

    s_tx.data = buff;
    s_tx.len = len;
    s_tx.offset = 0U;
    s_tx.active = true;
    s_send_done = false;

    err_t ret = enet_tcp_try_write_chunk();
    if (ret != ERR_OK && ret != ERR_MEM) { enet_tcp_send_fail(); return -1; }
    return 0;
}

/*---------------------------------------------------------------------*
 * TCP listen
 *---------------------------------------------------------------------*/
static void tcp_server_init(void)
{
    struct tcp_pcb *pcb = tcp_new();
    tcp_bind(pcb, IP_ADDR_ANY, MONITOR_TCP_LOCAL_PORT);
    pcb = tcp_listen(pcb);
    tcp_accept(pcb, monitor_tcp_accept);
}

/*---------------------------------------------------------------------*
 * lwIP periodic timer (custom GPTMR, not board_timer_create)
 *---------------------------------------------------------------------*/
void monitor_enet_timer_isr(void)
{
    if (gptmr_check_status(MONITOR_ENET_TIMER, GPTMR_CH_RLD_STAT_MASK(MONITOR_ENET_TIMER_CH))) {
        gptmr_clear_status(MONITOR_ENET_TIMER, GPTMR_CH_RLD_STAT_MASK(MONITOR_ENET_TIMER_CH));
        s_timer_cb();
    }
}
SDK_DECLARE_EXT_ISR_M(MONITOR_ENET_TIMER_IRQ, monitor_enet_timer_isr)

static void enet_timer_create(uint32_t ms, enet_timer_cb_t cb)
{
    uint32_t freq;
    gptmr_channel_config_t cfg;

    s_timer_cb = cb;
    gptmr_channel_get_default_config(MONITOR_ENET_TIMER, &cfg);
    clock_add_to_group(MONITOR_ENET_TIMER_CLK_NAME, 0);
    freq = clock_get_frequency(MONITOR_ENET_TIMER_CLK_NAME);
    cfg.reload = freq / 1000 * ms;
    gptmr_channel_config(MONITOR_ENET_TIMER, MONITOR_ENET_TIMER_CH, &cfg, false);
    gptmr_enable_irq(MONITOR_ENET_TIMER, GPTMR_CH_RLD_IRQ_MASK(MONITOR_ENET_TIMER_CH));
    intc_m_enable_irq_with_priority(MONITOR_ENET_TIMER_IRQ, 1);
    gptmr_start_counter(MONITOR_ENET_TIMER, MONITOR_ENET_TIMER_CH);
}

/*---------------------------------------------------------------------*
 * Public API
 *---------------------------------------------------------------------*/
int monitor_init(void)
{
    s_send_done = true;

    printf("LwIP Version: %s\n", LWIP_VERSION_STRING);

    /* Step 1: MAC / PHY init (SDK common.c) */
    if (enet_init(ENET) != 0) {
        printf("Enet initialization fails !!!\n");
        while (1) { }
    }

    /* Step 2: lwIP protocol stack */
    lwip_init();

    /* Step 3: network interface (IP / mask / gateway) */
    netif_config(&gnetif);

    /* Step 4: start services (DHCP, link detection) */
    enet_services(&gnetif);

    /* Step 5: lwIP periodic timer (custom GPTMR) */
    enet_timer_create(LWIP_APP_TIMER_INTERVAL, sys_timer_callback);

    /* Step 6: TCP server listen */
    tcp_server_init();

    monitor_task_init();
    monitor_task_output_register(enet_tcp_block_output);
    return 0;
}

void monitor_handle(void)
{
    enet_common_handler(&gnetif);
    enet_tcp_send_pump();
    monitor_task_handle();
}

bool monitor_send_is_idle(void)
{
    return (!s_tx.active) && s_send_done;
}
