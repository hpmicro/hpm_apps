/*
 * Copyright (c) 2022-2026 HPMicro
 *
 * SPDX-License-Identifier: BSD-3-Clause
 *
 * monitor_lobs: observe GPIO pin states (DI/DO/OE) of a selected signal group.
 *
 * Form-A: GET callbacks read the DI/DO/OE bitmaps synchronously from the GPIO
 * controller of the currently selected group. The actual register-level readout
 * is isolated in monitor_lobs_read_pin_map() so the GPIO mapping can be adapted
 * per SoC without touching the channel logic.
 *
 * Form-B: drives the LOBS peripheral to capture a pre/post-trigger window of
 * 128-bit samples (16 bytes each) into an .ahb_sram buffer, then serves the
 * captured samples back to the host via chunked bulk reads (see monitor_lobs.h
 * channel layout). The trigger state machine follows the official LOBS sample
 * (samples/drivers/lobs): state0 = signal trigger, state1 = counter finish.
 */

#include "monitor_lobs.h"

#include <stddef.h>
#include <string.h>
#include <stdio.h>

#include "hpm_soc.h"
#include "hpm_gpio_drv.h"
#include "hpm_lobs_drv.h"
#include "hpm_clock_drv.h"
#include "hpm_l1c_drv.h"

/*==============================================================================
 * Runtime state (Form-A)
 *============================================================================*/
static uint8_t s_lobs_group = MONITOR_LOBS_GROUP_PA;

/*==============================================================================
 * GPIO level readout (Form-A)
 *
 * Maps the logical LOBS signal group (PA..PZ) to a physical GPIO controller +
 * port index, then reads the DI / DO / OE 32-bit bitmaps.
 *
 * Signal group -> GPIO controller mapping. Which groups actually exist is a SoC
 * capability, so every entry is guarded by the port macro that only the parts
 * carrying that port define:
 *   - the general-purpose ports are controlled by GPIO0/1; after reset the
 *     GPIOM default lets GPIO0 control all of them, and every GPIO/FGPIO
 *     controller can read the IO input, so GPIO0 is used here;
 *   - PY is owned by PGPIO; PZ is owned by BGPIO (HPM6E00 only).
 * Port indices follow GPIO_DI_GPIOx macros from hpm_gpio_regs.h.
 *
 * The ports come in two runs, PA..PF and PV..PZ, and not every part wires up
 * every port. In the HPM5300 family the first run is only PA/PB, so the
 * contiguous run from PA may stop well before PF:
 *   HPM6E00 (6E80)  : PA-PF, PV-PZ                   (11 groups)
 *   HPM5E00 (5E31)  : PA-PF, PV-PY                   (no PZ: no BGPIO/BIOC)
 *   HPM6P00 (6P81)  : PA-PD, PX, PY                  (no PE/PF/PV/PW/PZ)
 *   HPM6800 (6880)  : PA-PF, PX, PY, PZ              (no PV/PW)
 *   HPM6750/6300    : PA-PD, PX, PY, PZ
 *   HPM5300/5100    : PA, PB, PX, PY
 *   HPM6200         : PA-PC, PX, PY, PZ
 * Groups present in the LOBS enumeration but absent on the part are left out of
 * the map; monitor_lobs_read_pin_map() reports 0 for them instead of
 * dereferencing a NULL base.
 *============================================================================*/
typedef struct {
    GPIO_Type *base;
    uint8_t    port;
} monitor_lobs_gpio_map_t;

/* First group index that has no GPIO controller on this part, derived from the
 * port set the SoC actually exposes (see the inventory above). Ports are laid
 * out in two runs -- PA..PF then PV..PZ -- so a gap can start at PE, at PV, at
 * PZ, or nowhere. */
#if defined(GPIO_DI_GPIOC) && defined(GPIO_DI_GPIOD)
    /* PA..PD present */
    #if defined(GPIO_DI_GPIOE) && defined(GPIO_DI_GPIOF)
        /* PA..PF present */
        #if defined(GPIO_DI_GPIOV) && defined(GPIO_DI_GPIOW)
            /* PA..PF and PV..PW present */
            #ifdef GPIO_DI_GPIOZ
                #define MONITOR_LOBS_GROUP_AVAIL_MAX (MONITOR_LOBS_GROUP_MAX)  /* PA..PZ */
            #else
                #define MONITOR_LOBS_GROUP_AVAIL_MAX (MONITOR_LOBS_GROUP_PZ)   /* PA..PY */
            #endif
        #else
            /* HPM6800: PA..PF then a gap at PV */
            #define MONITOR_LOBS_GROUP_AVAIL_MAX     (MONITOR_LOBS_GROUP_PV)
        #endif
    #else
        /* HPM6P00: PA..PD then a gap at PE */
        #define MONITOR_LOBS_GROUP_AVAIL_MAX         (MONITOR_LOBS_GROUP_PE)
    #endif
#else
    /* HPM5300/HPM5100: only PA/PB (then PX/PY), so the contiguous run from PA
     * ends at PC. HPM6200 has PA..PC, HPM6750/6300 have PA..PD -- those are
     * handled by the branches above. */
    #define MONITOR_LOBS_GROUP_AVAIL_MAX             (MONITOR_LOBS_GROUP_PC)
#endif

static const monitor_lobs_gpio_map_t s_lobs_gpio_map[MONITOR_LOBS_GROUP_MAX] = {
    [MONITOR_LOBS_GROUP_PA] = { HPM_GPIO0, GPIO_DI_GPIOA },
    [MONITOR_LOBS_GROUP_PB] = { HPM_GPIO0, GPIO_DI_GPIOB },
    [MONITOR_LOBS_GROUP_PC] = { HPM_GPIO0, GPIO_DI_GPIOC },
    [MONITOR_LOBS_GROUP_PD] = { HPM_GPIO0, GPIO_DI_GPIOD },
#ifdef GPIO_DI_GPIOE
    [MONITOR_LOBS_GROUP_PE] = { HPM_GPIO0, GPIO_DI_GPIOE },
#endif
#ifdef GPIO_DI_GPIOF
    [MONITOR_LOBS_GROUP_PF] = { HPM_GPIO0, GPIO_DI_GPIOF },
#endif
#ifdef GPIO_DI_GPIOV
    [MONITOR_LOBS_GROUP_PV] = { HPM_GPIO0, GPIO_DI_GPIOV },
#endif
#ifdef GPIO_DI_GPIOW
    [MONITOR_LOBS_GROUP_PW] = { HPM_GPIO0, GPIO_DI_GPIOW },
#endif
#ifdef GPIO_DI_GPIOX
    [MONITOR_LOBS_GROUP_PX] = { HPM_GPIO0, GPIO_DI_GPIOX },
#endif
#ifdef GPIO_DI_GPIOY
    [MONITOR_LOBS_GROUP_PY] = { HPM_PGPIO, 0U },
#endif
#ifdef GPIO_DI_GPIOZ
    [MONITOR_LOBS_GROUP_PZ] = { HPM_BGPIO, 0U },
#endif
};

static void monitor_lobs_read_pin_map(uint8_t group, uint32_t *di, uint32_t *do_map, uint32_t *oe)
{
    const monitor_lobs_gpio_map_t *map;

    if (group >= MONITOR_LOBS_GROUP_AVAIL_MAX) {
        group = MONITOR_LOBS_GROUP_PA;
    }
    map = &s_lobs_gpio_map[group];

    /* Groups without a controller on this SoC (PZ on HPM5E00) are left
     * uninitialized in the map; report an all-zero bitmap instead of
     * dereferencing a NULL base. */
    if (map->base == NULL) {
        if (di != NULL) {
            *di = 0U;
        }
        if (do_map != NULL) {
            *do_map = 0U;
        }
        if (oe != NULL) {
            *oe = 0U;
        }
        return;
    }

    if (di != NULL) {
        *di = map->base->DI[map->port].VALUE;
    }
    if (do_map != NULL) {
        *do_map = map->base->DO[map->port].VALUE;
    }
    if (oe != NULL) {
        *oe = map->base->OE[map->port].VALUE;
    }
}

/*==============================================================================
 * Form-B: triggered trace capture via the LOBS peripheral
 *============================================================================*/

/* Number of bulk-read blocks needed to cover the full capture buffer. */
#define MONITOR_LOBS_TRACE_MAX_BLOCKS \
    ((MONITOR_LOBS_TRACE_CNT_MAX + MONITOR_LOBS_TRACE_BLOCK_ENTRIES - 1U) / MONITOR_LOBS_TRACE_BLOCK_ENTRIES)

typedef struct {
    uint8_t  trigger_group;   /* port: MONITOR_LOBS_GROUP_* */
    uint8_t  trigger_pin;     /* pin 0..31 */
    uint8_t  trigger_signal;  /* monitor_lobs_trig_signal_t */
    uint8_t  trigger_mode;    /* monitor_lobs_trig_mode_t */
    uint32_t trace_len;       /* total samples to capture (<= TRACE_CNT_MAX) */
    uint32_t pretrig_len;     /* pre-trigger samples */
    uint8_t  sample_rate;     /* lobs_sample_rate_t (1-per-N) */

    /* Two-group sampling (STREAMCTRL.SEL=1): 8 sampled bits from 2 groups.
     * bit number = pin*3 + {0:DO, 1:OE, 2:DI}, range 0..95. */
    bool     two_group_en;    /* 0 = single group (Form-B legacy), 1 = two group */
    uint8_t  smp_grp1;        /* sample group 1 */
    uint8_t  smp_grp2;        /* sample group 2 */
    uint8_t  smp_bit1[4];     /* group1 bit numbers */
    uint8_t  smp_bit2[4];     /* group2 bit numbers */
} monitor_lobs_trace_cfg_t;

typedef struct {
    monitor_lobs_trace_cfg_t cfg;
    uint8_t  status;          /* monitor_lobs_trace_status_t */
    uint16_t block_index;     /* current bulk-read block */
    uint32_t read_seq;        /* cursor inside current block (uint64 units) */
} monitor_lobs_trace_ctx_t;

static monitor_lobs_trace_ctx_t s_trace;

/* Capture buffer lives in AHB SRAM so the LOBS DMA (AHB master) can write it.
 * static: file-local only (no cross-file reference); the host reads it via the
 * LOBS channel protocol (CH_TRACE_BLK/CH_TRACE_DATA), not via the ELF symbol. */
static MONITOR_NOCACHE_AHB_SECTION lobs_trace_data_t s_lobs_trace_buf[MONITOR_LOBS_TRACE_CNT_MAX];

static void monitor_lobs_trace_stop(void)
{
    /* LOBS locks its registers once RUN is set; to reconfigure we must
     * unlock, deinit (clears config), then re-apply everything. A stop may
     * also arrive without any prior start (host clicking stop in scroll
     * mode), so ensure the LOBS clock group like the start paths do before
     * touching the registers. */
    clock_add_to_group(clock_lobs, 0);
    lobs_unlock(HPM_LOBS);
    lobs_deinit(HPM_LOBS);
    lobs_lock(HPM_LOBS);
    s_trace.status = MONITOR_LOBS_TRACE_STATUS_IDLE;
    s_trace.block_index = 0U;
    s_trace.read_seq = 0U;
}

/* Bit position of the trigger pin inside the 96-bit group sample, according
 * to the selected trigger signal (pin*3 + {0:DO, 1:OE, 2:DI}). */
static uint32_t monitor_lobs_trigger_bit(void)
{
    switch (s_trace.cfg.trigger_signal) {
    case MONITOR_LOBS_TRIG_SIGNAL_DO:
        return LOBS_PIN_DO(s_trace.cfg.trigger_pin);
    case MONITOR_LOBS_TRIG_SIGNAL_OE:
        return LOBS_PIN_OE(s_trace.cfg.trigger_pin);
    default:
        return LOBS_PIN_DI(s_trace.cfg.trigger_pin);
    }
}

static uint16_t monitor_lobs_trace_start(void)
{
    lobs_ctrl_config_t ctrl_config;
    lobs_state_config_t state_config;
    uint32_t post_len;
    uint8_t mode;

    if ((s_trace.cfg.trace_len < 2U) || (s_trace.cfg.trace_len > MONITOR_LOBS_TRACE_CNT_MAX)) {
        return RESULT_PAYLOAD_ERR;
    }
    if (s_trace.cfg.pretrig_len >= s_trace.cfg.trace_len) {
        return RESULT_PAYLOAD_ERR;
    }
    if (s_trace.cfg.trigger_group >= MONITOR_LOBS_GROUP_AVAIL_MAX) {
        return RESULT_PAYLOAD_ERR;
    }

    /* The LOBS clock may not have been added to a clock group yet. */
    clock_add_to_group(clock_lobs, 0);

    /* A previous run may still hold the peripheral; reset first (idempotent). */
    lobs_unlock(HPM_LOBS);
    lobs_deinit(HPM_LOBS);

    memset(&ctrl_config, 0, sizeof(ctrl_config));
    ctrl_config.group_mode = s_trace.cfg.two_group_en ? lobs_two_group_8_bits : lobs_one_group_96_bits;
    ctrl_config.sample_rate = (lobs_sample_rate_t)s_trace.cfg.sample_rate;
    ctrl_config.start_addr = (uint32_t)(uintptr_t)&s_lobs_trace_buf[0];
    ctrl_config.end_addr = (uint32_t)(uintptr_t)&s_lobs_trace_buf[0] + (uint32_t)sizeof(s_lobs_trace_buf);
    lobs_ctrl_config(HPM_LOBS, &ctrl_config);

    /* Two-group sampling: route the 8 sampled bits from 2 groups via
     * GRPSELA / SIGSELA1/2 / SIGENA / GRPENA. Only enabled bits are routed;
     * a disabled slot reads back 0 (harmless). */
    if (s_trace.cfg.two_group_en) {
        lobs_two_group_mode_config_t gcfg;
        uint8_t i;

        memset(&gcfg, 0, sizeof(gcfg));
        gcfg.group_enable = true;
        gcfg.sig_group_num = (uint8_t)s_trace.cfg.smp_grp1;
        for (i = 0U; i < 4U; i++) {
            gcfg.sample_sig_bit[i] = s_trace.cfg.smp_bit1[i];
            gcfg.sample_sig_en[i] = (s_trace.cfg.smp_bit1[i] < 96U);
        }
        lobs_two_group_mode_config(HPM_LOBS, lobs_two_group_1, &gcfg);

        memset(&gcfg, 0, sizeof(gcfg));
        gcfg.group_enable = true;
        gcfg.sig_group_num = (uint8_t)s_trace.cfg.smp_grp2;
        for (i = 0U; i < 4U; i++) {
            gcfg.sample_sig_bit[i] = s_trace.cfg.smp_bit2[i];
            gcfg.sample_sig_en[i] = (s_trace.cfg.smp_bit2[i] < 96U);
        }
        lobs_two_group_mode_config(HPM_LOBS, lobs_two_group_2, &gcfg);
    }

    /* Trigger detection state machine. In one-group mode the trigger signal
     * must be selected from the same group as the sampled port. In two-group
     * mode the trigger signal is selected independently (state SIGSEL). */
    post_len = s_trace.cfg.trace_len - s_trace.cfg.pretrig_len;
    mode = s_trace.cfg.trigger_mode;

    if ((mode == MONITOR_LOBS_TRIG_MODE_RISING) || (mode == MONITOR_LOBS_TRIG_MODE_FALLING)) {
        /* --- edge trigger: state0 idle level -> state1 edge -> state2 counter --- */
        memset(&state_config, 0, sizeof(state_config));
        state_config.sig_group_num = (lobs_signal_group_t)s_trace.cfg.trigger_group;
        state_config.cmp_mode = lobs_sig_cmp_mode;
        state_config.state_chg_condition = lobs_sig_equal_golden;
        state_config.cmp_sig_bit[0] = monitor_lobs_trigger_bit();
        state_config.cmp_sig_en[0] = true;
        state_config.cmp_sig_en[1] = false;
        state_config.cmp_sig_en[2] = false;
        state_config.cmp_sig_en[3] = false;
        /* state0 waits for the level before the edge (low for rising, high for falling) */
        state_config.cmp_golden_value[0] = (mode == MONITOR_LOBS_TRIG_MODE_FALLING) ? true : false;
        state_config.next_state = lobs_next_state_1;
        lobs_state_config(HPM_LOBS, lobs_state_0, &state_config);

        memset(&state_config, 0, sizeof(state_config));
        state_config.sig_group_num = (lobs_signal_group_t)s_trace.cfg.trigger_group;
        state_config.cmp_mode = lobs_sig_cmp_mode;
        state_config.state_chg_condition = lobs_sig_equal_golden;
        state_config.cmp_sig_bit[0] = monitor_lobs_trigger_bit();
        state_config.cmp_sig_en[0] = true;
        state_config.cmp_sig_en[1] = false;
        state_config.cmp_sig_en[2] = false;
        state_config.cmp_sig_en[3] = false;
        /* state1 detects the opposite level (the edge itself) */
        state_config.cmp_golden_value[0] = (mode == MONITOR_LOBS_TRIG_MODE_RISING) ? true : false;
        state_config.next_state = lobs_next_state_2;
        lobs_state_config(HPM_LOBS, lobs_state_1, &state_config);

        /* state2: counter trigger — capture post_len samples then finish */
        memset(&state_config, 0, sizeof(state_config));
        state_config.sig_group_num = (lobs_signal_group_t)s_trace.cfg.trigger_group;
        state_config.cmp_mode = lobs_cnt_cmp_mode;
        state_config.state_chg_condition = lobs_cnt_matched;
        state_config.next_state = lobs_next_state_finish;
        state_config.cmp_counter = post_len;
        state_config.cmp_sig_en[0] = false;
        state_config.cmp_sig_en[1] = false;
        state_config.cmp_sig_en[2] = false;
        state_config.cmp_sig_en[3] = false;
        lobs_state_config(HPM_LOBS, lobs_state_2, &state_config);

        lobs_set_state_enable(HPM_LOBS, lobs_state_0, true);
        lobs_set_state_enable(HPM_LOBS, lobs_state_1, true);
        lobs_set_state_enable(HPM_LOBS, lobs_state_2, true);
    } else {
        /* --- level trigger: state0 match -> state1 counter --- */
        memset(&state_config, 0, sizeof(state_config));
        state_config.sig_group_num = (lobs_signal_group_t)s_trace.cfg.trigger_group;
        state_config.cmp_mode = lobs_sig_cmp_mode;
        state_config.state_chg_condition = lobs_sig_equal_golden;
        state_config.next_state = lobs_next_state_1;
        state_config.cmp_sig_bit[0] = monitor_lobs_trigger_bit();
        state_config.cmp_sig_en[0] = true;
        state_config.cmp_sig_en[1] = false;
        state_config.cmp_sig_en[2] = false;
        state_config.cmp_sig_en[3] = false;
        state_config.cmp_golden_value[0] = (mode == MONITOR_LOBS_TRIG_MODE_HIGH) ? true : false;
        lobs_state_config(HPM_LOBS, lobs_state_0, &state_config);

        /* state1: counter trigger — capture post_len samples then finish */
        memset(&state_config, 0, sizeof(state_config));
        state_config.sig_group_num = (lobs_signal_group_t)s_trace.cfg.trigger_group;
        state_config.cmp_mode = lobs_cnt_cmp_mode;
        state_config.state_chg_condition = lobs_cnt_matched;
        state_config.next_state = lobs_next_state_finish;
        state_config.cmp_counter = post_len;
        state_config.cmp_sig_en[0] = false;
        state_config.cmp_sig_en[1] = false;
        state_config.cmp_sig_en[2] = false;
        state_config.cmp_sig_en[3] = false;
        lobs_state_config(HPM_LOBS, lobs_state_1, &state_config);

        lobs_set_state_enable(HPM_LOBS, lobs_state_0, true);
        lobs_set_state_enable(HPM_LOBS, lobs_state_1, true);
    }

    lobs_set_pre_trig_enable(HPM_LOBS, true);
    lobs_set_enable(HPM_LOBS, true);
    lobs_lock(HPM_LOBS);

    s_trace.status = MONITOR_LOBS_TRACE_STATUS_RUNNING;
    s_trace.block_index = 0U;
    s_trace.read_seq = 0U;
    return RESULT_SUCCESS;
}

/* Lazily advance the trace status: called from the STAT GET callback. */
static void monitor_lobs_trace_poll(void)
{
    if (s_trace.status == MONITOR_LOBS_TRACE_STATUS_RUNNING) {
        if (lobs_is_trace_finish(HPM_LOBS)) {
            /* LOBS is an AHB master: it writes the trace buffer directly into
             * the (cacheable) AHB SRAM, bypassing the CPU data cache. Invalidate
             * the buffer's cache lines so subsequent CPU reads (TRACE_DATA GET
             * callbacks) see the freshly captured samples instead of stale zeros. */
            if (l1c_dc_is_enabled()) {
                uint32_t aligned_start = HPM_L1C_CACHELINE_ALIGN_DOWN((uint32_t)(uintptr_t)&s_lobs_trace_buf[0]);
                uint32_t aligned_end = HPM_L1C_CACHELINE_ALIGN_UP((uint32_t)(uintptr_t)&s_lobs_trace_buf[0] + (uint32_t)sizeof(s_lobs_trace_buf));
                l1c_dc_invalidate(aligned_start, aligned_end - aligned_start);
            }

            /* --- DIAGNOSTIC: dump LOBS write target + raw buffer vs live GPIO --- */
            s_trace.status = MONITOR_LOBS_TRACE_STATUS_DONE;
        }
    }
}

/*==============================================================================
 * Form-C: free-run / scrolling capture via LOBS continuous sampling
 *
 * LOBS is configured with state0 sampling enabled but NO trigger comparison,
 * so it never transitions state, never reaches FINALSTATE, and keeps writing
 * sampled entries into the circular trace buffer forever. Each host frame:
 *   1. host sets SCROLL_BLK (any value) -> firmware snapshots the current
 *      FINALADDR as the window end and resets the read cursor
 *   2. host streams SCROLL_DATA (2 x uint64 per 16-byte entry) for WINDOW
 *      entries, reading the WINDOW samples that end at the snapshot point
 *============================================================================*/
typedef struct {
    uint8_t  status;        /* monitor_lobs_scroll_status_t */
    uint16_t window_len;    /* samples per frame */
    uint16_t block_index;
    uint32_t read_seq;      /* entry cursor within current window */
    uint32_t window_end;    /* FINALADDR snapshot of frame end */
} monitor_lobs_scroll_ctx_t;

static monitor_lobs_scroll_ctx_t s_scroll;

/* Freeze-frame snapshot: memcpy'd from the LOBS trace buffer while LOBS is
 * paused on each frame, so host reads never race the running write pointer. */
static lobs_trace_data_t s_scroll_snap[MONITOR_LOBS_TRACE_CNT_MAX];

static void monitor_lobs_scroll_stop(void)
{
    /* Same as trace_stop: a stop without a prior start must not touch the
     * LOBS registers while the peripheral clock is still gated. */
    clock_add_to_group(clock_lobs, 0);
    lobs_unlock(HPM_LOBS);
    lobs_deinit(HPM_LOBS);
    lobs_lock(HPM_LOBS);
    printf("[LOBS] scroll_stop\n");
    s_scroll.status = MONITOR_LOBS_SCROLL_STATUS_IDLE;
    s_scroll.block_index = 0U;
    s_scroll.read_seq = 0U;
}

static uint16_t monitor_lobs_scroll_start(void)
{
    lobs_ctrl_config_t ctrl_config;
    lobs_state_config_t state_config;

    /* Reuse the trigger config's port / sample rate (set via Form-B channels). */
    if (s_trace.cfg.trigger_group >= MONITOR_LOBS_GROUP_AVAIL_MAX) {
        return RESULT_PAYLOAD_ERR;
    }
    if ((s_scroll.window_len < 16U) || (s_scroll.window_len > MONITOR_LOBS_TRACE_CNT_MAX)) {
        return RESULT_PAYLOAD_ERR;
    }

    printf("[LOBS] scroll_start grp=%u rate=%u win=%u\n",
           (unsigned)s_trace.cfg.trigger_group, (unsigned)s_trace.cfg.sample_rate,
           (unsigned)s_scroll.window_len);

    clock_add_to_group(clock_lobs, 0);

    lobs_unlock(HPM_LOBS);
    lobs_deinit(HPM_LOBS);

    memset(&ctrl_config, 0, sizeof(ctrl_config));
    ctrl_config.group_mode = lobs_one_group_96_bits;
    ctrl_config.sample_rate = (lobs_sample_rate_t)s_trace.cfg.sample_rate;
    ctrl_config.start_addr = (uint32_t)(uintptr_t)&s_lobs_trace_buf[0];
    ctrl_config.end_addr = (uint32_t)(uintptr_t)&s_lobs_trace_buf[0] + (uint32_t)sizeof(s_lobs_trace_buf);
    lobs_ctrl_config(HPM_LOBS, &ctrl_config);

    /* state0: sample the whole group continuously, NO trigger comparison
     * (all-zero config -> COMP disabled), so it never leaves state0 and never
     * sets FINALSTATE. ACTION.TRACE=1 is applied by set_state_enable. */
    memset(&state_config, 0, sizeof(state_config));
    state_config.sig_group_num = (lobs_signal_group_t)s_trace.cfg.trigger_group;
    lobs_state_config(HPM_LOBS, lobs_state_0, &state_config);

    lobs_set_state_enable(HPM_LOBS, lobs_state_0, true);
    lobs_set_pre_trig_enable(HPM_LOBS, true);
    lobs_set_enable(HPM_LOBS, true);
    lobs_lock(HPM_LOBS);

    s_scroll.status = MONITOR_LOBS_SCROLL_STATUS_RUNNING;
    s_scroll.block_index = 0U;
    s_scroll.read_seq = 0U;
    return RESULT_SUCCESS;
}

/* Wrap an absolute address into the circular trace buffer range. */
static uint32_t monitor_lobs_scroll_wrap(uint32_t addr)
{
    uint32_t base = (uint32_t)(uintptr_t)&s_lobs_trace_buf[0];
    uint32_t ring = (uint32_t)sizeof(s_lobs_trace_buf);

    if (addr < base) {
        addr += ring;   /* handle underflow of at most one ring */
    }
    return base + ((addr - base) % ring);
}

/* Snap the frame: lock current write pointer as window end, reset cursor. */
static void monitor_lobs_scroll_snapshot(void)
{
    uint32_t fa;
    uint32_t base = (uint32_t)(uintptr_t)&s_lobs_trace_buf[0];
    uint32_t ring = (uint32_t)sizeof(s_lobs_trace_buf);
    uint32_t start;
    uint32_t bytes;

    /* Pause LOBS so the trace buffer is frozen while we snapshot it. */
    lobs_unlock(HPM_LOBS);
    lobs_set_enable(HPM_LOBS, false);

    /* LOBS writes the buffer bypassing the CPU cache: invalidate before reads. */
    if (l1c_dc_is_enabled()) {
        uint32_t aligned_start = HPM_L1C_CACHELINE_ALIGN_DOWN(base);
        uint32_t aligned_end = HPM_L1C_CACHELINE_ALIGN_UP(base + ring);
        l1c_dc_invalidate(aligned_start, aligned_end - aligned_start);
    }

    /* FINALADDR tracks the write pointer at "record start + 12" (always
     * 4-byte aligned, 16-byte records => FINALADDR % 16 == 12). Align it
     * down to the last complete record's start address. */
    fa = lobs_get_final_address(HPM_LOBS);
    s_scroll.window_end = (fa >= 12U) ? (fa - 12U) : fa;

    /* Copy the whole window into the RAM snapshot in one shot, handling a
     * ring wrap by splitting into two memcpy calls. */
    start = monitor_lobs_scroll_wrap(s_scroll.window_end - (uint32_t)(s_scroll.window_len - 1U) * 16U);
    bytes = (uint32_t)s_scroll.window_len * 16U;
    if (start + bytes <= base + ring) {
        memcpy(s_scroll_snap, (const void *)(uintptr_t)start, bytes);
    } else {
        uint32_t first = base + ring - start;
        memcpy(s_scroll_snap, (const void *)(uintptr_t)start, first);
        memcpy((uint8_t *)s_scroll_snap + first, (const void *)(uintptr_t)base, bytes - first);
    }

    /* Resume sampling. */
    lobs_set_enable(HPM_LOBS, true);
    lobs_lock(HPM_LOBS);

    /* --- DIAGNOSTIC: PF02 window stat (temporary, for flicker triage) --- */
    {
        uint32_t z = 0U, tr = 0U, prv = 0xFFU, i;
        for (i = 0U; i < s_scroll.window_len; i++) {
            const uint8_t *ep = (const uint8_t *)&s_scroll_snap[i];
            uint32_t v = (ep[4 + (8U >> 3)] >> (8U & 7U)) & 1U; /* pin2 DI = bit 8 */
            if (v == 0U) {
                z++;
            }
            if ((i > 0U) && (v != prv)) {
                tr++;
            }
            prv = v;
        }
        printf("[LOBS] win stat PF02 DI: zero=%u transition=%u len=%u\n",
               (unsigned)z, (unsigned)tr, (unsigned)s_scroll.window_len);
    }
    /* --- END DIAGNOSTIC --- */

    s_scroll.block_index = 0U;
    s_scroll.read_seq = 0U;
}

/*==============================================================================
 * Channel helpers
 *============================================================================*/
bool monitor_lobs_is_channel(uint16_t channel)
{
    return (channel >= MONITOR_LOBS_BASE_CHANNEL) && (channel <= MONITOR_LOBS_CHANNEL_MAX);
}

/* ---- Diagnostic wrappers: log every channel request + result code ---- */
static uint16_t monitor_lobs_channel_get_inner(uint16_t channel, uint8_t type,
                                               uint8_t *data, uint16_t data_len);
static uint16_t monitor_lobs_channel_set_inner(uint16_t channel, uint8_t type,
                                               const uint8_t *data, uint16_t data_len);

uint16_t monitor_lobs_channel_get(uint16_t channel, uint8_t type,
                                  uint8_t *data, uint16_t data_len)
{
    uint16_t ret = monitor_lobs_channel_get_inner(channel, type, data, data_len);
    if (ret != RESULT_SUCCESS) {
        printf("[LOBS] GET ch=%u type=%u len=%u ret=0x%04X\n",
               (unsigned)channel, (unsigned)type, (unsigned)data_len, (unsigned)ret);
    }
    return ret;
}

uint16_t monitor_lobs_channel_set(uint16_t channel, uint8_t type,
                                  const uint8_t *data, uint16_t data_len)
{
    uint16_t ret = monitor_lobs_channel_set_inner(channel, type, data, data_len);
    if (ret != RESULT_SUCCESS) {
        printf("[LOBS] SET ch=%u type=%u len=%u ret=0x%04X\n",
               (unsigned)channel, (unsigned)type, (unsigned)data_len, (unsigned)ret);
    }
    return ret;
}


void monitor_lobs_init(void)
{
    s_lobs_group = MONITOR_LOBS_GROUP_PA;

    s_trace.cfg.trigger_group = MONITOR_LOBS_GROUP_PA;
    s_trace.cfg.trigger_pin = 0U;
    s_trace.cfg.trigger_signal = MONITOR_LOBS_TRIG_SIGNAL_DI;
    s_trace.cfg.trigger_mode = MONITOR_LOBS_TRIG_MODE_HIGH;
    s_trace.cfg.trace_len = MONITOR_LOBS_TRACE_CNT_MAX;
    s_trace.cfg.pretrig_len = 64U;
    s_trace.cfg.sample_rate = (uint8_t)lobs_sample_1_per_7;
    s_trace.cfg.two_group_en = false;
    s_trace.cfg.smp_grp1 = MONITOR_LOBS_GROUP_PA;
    s_trace.cfg.smp_grp2 = MONITOR_LOBS_GROUP_PB;
    s_trace.cfg.smp_bit1[0] = LOBS_PIN_DI(0U);   /* PA00 DI */
    s_trace.cfg.smp_bit1[1] = LOBS_PIN_DI(1U);   /* PA01 DI */
    s_trace.cfg.smp_bit1[2] = LOBS_PIN_DI(2U);   /* PA02 DI */
    s_trace.cfg.smp_bit1[3] = LOBS_PIN_DI(3U);   /* PA03 DI */
    s_trace.cfg.smp_bit2[0] = LOBS_PIN_DI(0U);   /* PB00 DI */
    s_trace.cfg.smp_bit2[1] = LOBS_PIN_DI(1U);   /* PB01 DI */
    s_trace.cfg.smp_bit2[2] = LOBS_PIN_DI(2U);   /* PB02 DI */
    s_trace.cfg.smp_bit2[3] = LOBS_PIN_DI(3U);   /* PB03 DI */
    s_trace.status = MONITOR_LOBS_TRACE_STATUS_IDLE;
    s_trace.block_index = 0U;
    s_trace.read_seq = 0U;

    s_scroll.status = MONITOR_LOBS_SCROLL_STATUS_IDLE;
    s_scroll.window_len = MONITOR_LOBS_SCROLL_WINDOW_DEFAULT;
    s_scroll.block_index = 0U;
    s_scroll.read_seq = 0U;
    s_scroll.window_end = 0U;
}

static uint16_t monitor_lobs_channel_get_inner(uint16_t channel, uint8_t type,
                                               uint8_t *data, uint16_t data_len)
{
    if (!monitor_lobs_is_channel(channel)) {
        return RESULT_PAYLOAD_ERR;
    }
    if (data == NULL) {
        return RESULT_PAYLOAD_ERR;
    }

    switch (channel) {
    case MONITOR_LOBS_CH_GROUP:
        if ((type != TYPE_UINT8) || (data_len != sizeof(uint8_t))) {
            return RESULT_DATA_TYPE_ERR;
        }
        *(uint8_t *)data = s_lobs_group;
        break;
    case MONITOR_LOBS_CH_DI:
    case MONITOR_LOBS_CH_DO:
    case MONITOR_LOBS_CH_OE:
    {
        uint32_t di;
        uint32_t do_map;
        uint32_t oe;

        if ((type != TYPE_UINT32) || (data_len != sizeof(uint32_t))) {
            return RESULT_DATA_TYPE_ERR;
        }
        monitor_lobs_read_pin_map(s_lobs_group, &di, &do_map, &oe);
        switch (channel) {
        case MONITOR_LOBS_CH_DI:
            *(uint32_t *)data = di;
            break;
        case MONITOR_LOBS_CH_DO:
            *(uint32_t *)data = do_map;
            break;
        default:
            *(uint32_t *)data = oe;
            break;
        }
        break;
    }
    case MONITOR_LOBS_CH_TRACE_STAT:
        if ((type != TYPE_UINT8) || (data_len != sizeof(uint8_t))) {
            return RESULT_DATA_TYPE_ERR;
        }
        monitor_lobs_trace_poll();
        *(uint8_t *)data = s_trace.status;
        break;
    case MONITOR_LOBS_CH_TRIG_GROUP:
        if ((type != TYPE_UINT8) || (data_len != sizeof(uint8_t))) {
            return RESULT_DATA_TYPE_ERR;
        }
        *(uint8_t *)data = s_trace.cfg.trigger_group;
        break;
    case MONITOR_LOBS_CH_TRIG_PIN:
        if ((type != TYPE_UINT8) || (data_len != sizeof(uint8_t))) {
            return RESULT_DATA_TYPE_ERR;
        }
        *(uint8_t *)data = s_trace.cfg.trigger_pin;
        break;
    case MONITOR_LOBS_CH_TRIG_SIGNAL:
        if ((type != TYPE_UINT8) || (data_len != sizeof(uint8_t))) {
            return RESULT_DATA_TYPE_ERR;
        }
        *(uint8_t *)data = s_trace.cfg.trigger_signal;
        break;
    case MONITOR_LOBS_CH_TRIG_MODE:
        if ((type != TYPE_UINT8) || (data_len != sizeof(uint8_t))) {
            return RESULT_DATA_TYPE_ERR;
        }
        *(uint8_t *)data = s_trace.cfg.trigger_mode;
        break;
    case MONITOR_LOBS_CH_TRACE_LEN:
        if ((type != TYPE_UINT32) || (data_len != sizeof(uint32_t))) {
            return RESULT_DATA_TYPE_ERR;
        }
        *(uint32_t *)data = s_trace.cfg.trace_len;
        break;
    case MONITOR_LOBS_CH_PRETRIG_LEN:
        if ((type != TYPE_UINT32) || (data_len != sizeof(uint32_t))) {
            return RESULT_DATA_TYPE_ERR;
        }
        *(uint32_t *)data = s_trace.cfg.pretrig_len;
        break;
    case MONITOR_LOBS_CH_SAMPLE_RATE:
        if ((type != TYPE_UINT8) || (data_len != sizeof(uint8_t))) {
            return RESULT_DATA_TYPE_ERR;
        }
        *(uint8_t *)data = s_trace.cfg.sample_rate;
        break;
    case MONITOR_LOBS_CH_TRACE_CTRL:
        /* SETVALUE performs a write-then-read-back confirmation; report 0. */
        if ((type != TYPE_UINT8) || (data_len != sizeof(uint8_t))) {
            return RESULT_DATA_TYPE_ERR;
        }
        *(uint8_t *)data = 0U;
        break;
    case MONITOR_LOBS_CH_TRACE_BLK:
        if ((type != TYPE_UINT16) || (data_len != sizeof(uint16_t))) {
            return RESULT_DATA_TYPE_ERR;
        }
        *(uint16_t *)data = s_trace.block_index;
        break;
    case MONITOR_LOBS_CH_TRACE_FINAL_ADDR:
        if ((type != TYPE_UINT32) || (data_len != sizeof(uint32_t))) {
            return RESULT_DATA_TYPE_ERR;
        }
        *(uint32_t *)data = lobs_get_final_address(HPM_LOBS);
        break;
    case MONITOR_LOBS_CH_TRACE_TRIG_ADDR1:
    case MONITOR_LOBS_CH_TRACE_TRIG_ADDR2:
    case MONITOR_LOBS_CH_TRACE_TRIG_ADDR3:
    case MONITOR_LOBS_CH_TRACE_TRIG_ADDR4:
        if ((type != TYPE_UINT32) || (data_len != sizeof(uint32_t))) {
            return RESULT_DATA_TYPE_ERR;
        }
#if defined(HPM_IP_FEATURE_LOBS_TRIG_ADDR) && (HPM_IP_FEATURE_LOBS_TRIG_ADDR)
        switch (channel) {
        case MONITOR_LOBS_CH_TRACE_TRIG_ADDR1:
            *(uint32_t *)data = lobs_get_trig_address(HPM_LOBS, lobs_trig_addr_idx_1);
            break;
        case MONITOR_LOBS_CH_TRACE_TRIG_ADDR2:
            *(uint32_t *)data = lobs_get_trig_address(HPM_LOBS, lobs_trig_addr_idx_2);
            break;
        case MONITOR_LOBS_CH_TRACE_TRIG_ADDR3:
            *(uint32_t *)data = lobs_get_trig_address(HPM_LOBS, lobs_trig_addr_idx_3);
            break;
        default:
            *(uint32_t *)data = lobs_get_trig_address(HPM_LOBS, lobs_trig_addr_idx_4);
            break;
        }
#else
        *(uint32_t *)data = 0U;
#endif
        break;
    case MONITOR_LOBS_CH_TRACE_DATA:
    {
        uint32_t entry;
        const uint8_t *src;
        static const uint8_t s_zero8[8] = { 0 };

        if ((type != TYPE_UINT64) || (data_len != sizeof(uint64_t))) {
            return RESULT_DATA_TYPE_ERR;
        }
        if (s_trace.status != MONITOR_LOBS_TRACE_STATUS_DONE) {
            return RESULT_GET_ERR;
        }
        /* Bulk read: the host sets CH_TRACE_BLK, then issues N consecutive
         * GETs on CH_TRACE_DATA; each call returns the next uint64 half of the
         * current block (16 bytes per captured sample = 2 x uint64). */
        entry = ((uint32_t)s_trace.block_index * MONITOR_LOBS_TRACE_BLOCK_ENTRIES) + (s_trace.read_seq >> 1);
        if (entry < s_trace.cfg.trace_len) {
            src = (const uint8_t *)&s_lobs_trace_buf[entry] + ((s_trace.read_seq & 1U) * 8U);
        } else {
            src = s_zero8;
        }
        /* --- DIAGNOSTIC: first TRACE_DATA read vs the buffer dumped in trace_poll --- */
        if ((s_trace.read_seq == 0U) && (s_trace.block_index == 0U)) {
            const uint8_t *dbg = (const uint8_t *)&s_lobs_trace_buf[0];
            uint32_t dd0, dd1, dd2;
            uint32_t dcnt = ((uint32_t)dbg[3] << 16) | ((uint32_t)dbg[2] << 8) | (uint32_t)dbg[1];
            memcpy(&dd0, dbg + 4, 4);
            memcpy(&dd1, dbg + 8, 4);
            memcpy(&dd2, dbg + 12, 4);
            printf("[LOBS] DATA first read: hdr=0x%02X cnt=0x%06X d0=0x%08X d1=0x%08X d2=0x%08X (entry0)\n",
                   dbg[0], (unsigned)dcnt, (unsigned)dd0, (unsigned)dd1, (unsigned)dd2);
        }
        /* --- END DIAGNOSTIC --- */
        memcpy(data, src, sizeof(uint64_t));
        s_trace.read_seq++;
        break;
    }
    case MONITOR_LOBS_CH_SCROLL_CTRL:
        if ((type != TYPE_UINT8) || (data_len != sizeof(uint8_t))) {
            return RESULT_DATA_TYPE_ERR;
        }
        /* Read-back for the write-then-verify handshake. */
        *(uint8_t *)data = s_scroll.status;
        break;
    case MONITOR_LOBS_CH_SCROLL_STAT:
        if ((type != TYPE_UINT8) || (data_len != sizeof(uint8_t))) {
            return RESULT_DATA_TYPE_ERR;
        }
        *(uint8_t *)data = s_scroll.status;
        break;
    case MONITOR_LOBS_CH_SCROLL_WINDOW:
        if ((type != TYPE_UINT16) || (data_len != sizeof(uint16_t))) {
            return RESULT_DATA_TYPE_ERR;
        }
        *(uint16_t *)data = s_scroll.window_len;
        break;
    case MONITOR_LOBS_CH_SCROLL_BLK:
        if ((type != TYPE_UINT16) || (data_len != sizeof(uint16_t))) {
            return RESULT_DATA_TYPE_ERR;
        }
        /* Read-back for the write-then-verify handshake. */
        *(uint16_t *)data = s_scroll.block_index;
        break;
    case MONITOR_LOBS_CH_SCROLL_FINAL_ADDR:
        if ((type != TYPE_UINT32) || (data_len != sizeof(uint32_t))) {
            return RESULT_DATA_TYPE_ERR;
        }
        *(uint32_t *)data = lobs_get_final_address(HPM_LOBS);
        break;
    case MONITOR_LOBS_CH_SCROLL_DATA:
    {
        uint32_t entry;
        const uint8_t *src;
        static const uint8_t s_zero8[8] = { 0 };

        if ((type != TYPE_UINT64) || (data_len != sizeof(uint64_t))) {
            return RESULT_DATA_TYPE_ERR;
        }
        if (s_scroll.status != MONITOR_LOBS_SCROLL_STATUS_RUNNING) {
            return RESULT_GET_ERR;
        }
        /* The window covers WINDOW entries, read from the frozen RAM snapshot. */
        entry = s_scroll.read_seq >> 1;
        if (entry < s_scroll.window_len) {
            src = (const uint8_t *)&s_scroll_snap[entry] + ((s_scroll.read_seq & 1U) * 8U);
        } else {
            src = s_zero8;
        }
        memcpy(data, src, sizeof(uint64_t));
        s_scroll.read_seq++;
        break;
    }
    case MONITOR_LOBS_CH_SMP_MODE:
        if ((type != TYPE_UINT8) || (data_len != sizeof(uint8_t))) {
            return RESULT_DATA_TYPE_ERR;
        }
        *(uint8_t *)data = s_trace.cfg.two_group_en ? 1U : 0U;
        break;
    case MONITOR_LOBS_CH_SMP_GRP1:
        if ((type != TYPE_UINT8) || (data_len != sizeof(uint8_t))) {
            return RESULT_DATA_TYPE_ERR;
        }
        *(uint8_t *)data = s_trace.cfg.smp_grp1;
        break;
    case MONITOR_LOBS_CH_SMP_GRP2:
        if ((type != TYPE_UINT8) || (data_len != sizeof(uint8_t))) {
            return RESULT_DATA_TYPE_ERR;
        }
        *(uint8_t *)data = s_trace.cfg.smp_grp2;
        break;
    case MONITOR_LOBS_CH_SMP_BIT1_0:
    case MONITOR_LOBS_CH_SMP_BIT1_1:
    case MONITOR_LOBS_CH_SMP_BIT1_2:
    case MONITOR_LOBS_CH_SMP_BIT1_3:
    case MONITOR_LOBS_CH_SMP_BIT2_0:
    case MONITOR_LOBS_CH_SMP_BIT2_1:
    case MONITOR_LOBS_CH_SMP_BIT2_2:
    case MONITOR_LOBS_CH_SMP_BIT2_3:
    {
        uint8_t idx;

        if ((type != TYPE_UINT8) || (data_len != sizeof(uint8_t))) {
            return RESULT_DATA_TYPE_ERR;
        }
        idx = (uint8_t)(channel - MONITOR_LOBS_CH_SMP_BIT1_0);
        *(uint8_t *)data = (idx < 4U) ? s_trace.cfg.smp_bit1[idx] : s_trace.cfg.smp_bit2[idx - 4U];
        break;
    }
    default:
        return RESULT_PAYLOAD_ERR;
    }
    return RESULT_SUCCESS;
}

static uint16_t monitor_lobs_channel_set_inner(uint16_t channel, uint8_t type,
                                               const uint8_t *data, uint16_t data_len)
{
    if (!monitor_lobs_is_channel(channel)) {
        return RESULT_PAYLOAD_ERR;
    }
    if (data == NULL) {
        return RESULT_PAYLOAD_ERR;
    }

    switch (channel) {
    case MONITOR_LOBS_CH_GROUP:
        if ((type != TYPE_UINT8) || (data_len != sizeof(uint8_t))) {
            return RESULT_DATA_TYPE_ERR;
        }
        if (*(const uint8_t *)data >= MONITOR_LOBS_GROUP_AVAIL_MAX) {
            return RESULT_PAYLOAD_ERR;
        }
        s_lobs_group = *(const uint8_t *)data;
        break;
    case MONITOR_LOBS_CH_TRIG_GROUP:
        if ((type != TYPE_UINT8) || (data_len != sizeof(uint8_t))) {
            return RESULT_DATA_TYPE_ERR;
        }
        if (*(const uint8_t *)data >= MONITOR_LOBS_GROUP_AVAIL_MAX) {
            return RESULT_PAYLOAD_ERR;
        }
        s_trace.cfg.trigger_group = *(const uint8_t *)data;
        break;
    case MONITOR_LOBS_CH_TRIG_PIN:
        if ((type != TYPE_UINT8) || (data_len != sizeof(uint8_t))) {
            return RESULT_DATA_TYPE_ERR;
        }
        if (*(const uint8_t *)data > 31U) {
            return RESULT_PAYLOAD_ERR;
        }
        s_trace.cfg.trigger_pin = *(const uint8_t *)data;
        break;
    case MONITOR_LOBS_CH_TRIG_SIGNAL:
        if ((type != TYPE_UINT8) || (data_len != sizeof(uint8_t))) {
            return RESULT_DATA_TYPE_ERR;
        }
        if (*(const uint8_t *)data > MONITOR_LOBS_TRIG_SIGNAL_OE) {
            return RESULT_PAYLOAD_ERR;
        }
        s_trace.cfg.trigger_signal = *(const uint8_t *)data;
        break;
    case MONITOR_LOBS_CH_TRIG_MODE:
        if ((type != TYPE_UINT8) || (data_len != sizeof(uint8_t))) {
            return RESULT_DATA_TYPE_ERR;
        }
        if (*(const uint8_t *)data > MONITOR_LOBS_TRIG_MODE_FALLING) {
            return RESULT_PAYLOAD_ERR;
        }
        s_trace.cfg.trigger_mode = *(const uint8_t *)data;
        break;
    case MONITOR_LOBS_CH_TRACE_LEN:
        if ((type != TYPE_UINT32) || (data_len != sizeof(uint32_t))) {
            return RESULT_DATA_TYPE_ERR;
        }
        if ((*(const uint32_t *)data < 2U) || (*(const uint32_t *)data > MONITOR_LOBS_TRACE_CNT_MAX)) {
            return RESULT_PAYLOAD_ERR;
        }
        s_trace.cfg.trace_len = *(const uint32_t *)data;
        break;
    case MONITOR_LOBS_CH_PRETRIG_LEN:
        if ((type != TYPE_UINT32) || (data_len != sizeof(uint32_t))) {
            return RESULT_DATA_TYPE_ERR;
        }
        if (*(const uint32_t *)data >= s_trace.cfg.trace_len) {
            return RESULT_PAYLOAD_ERR;
        }
        s_trace.cfg.pretrig_len = *(const uint32_t *)data;
        break;
    case MONITOR_LOBS_CH_SAMPLE_RATE:
        if ((type != TYPE_UINT8) || (data_len != sizeof(uint8_t))) {
            return RESULT_DATA_TYPE_ERR;
        }
        if ((*(const uint8_t *)data != (uint8_t)lobs_sample_1_per_5) &&
            (*(const uint8_t *)data != (uint8_t)lobs_sample_1_per_6) &&
            (*(const uint8_t *)data != (uint8_t)lobs_sample_1_per_7)) {
            return RESULT_PAYLOAD_ERR;
        }
        s_trace.cfg.sample_rate = *(const uint8_t *)data;
        break;
    case MONITOR_LOBS_CH_TRACE_CTRL:
        if ((type != TYPE_UINT8) || (data_len != sizeof(uint8_t))) {
            return RESULT_DATA_TYPE_ERR;
        }
        if (*(const uint8_t *)data == 1U) {
            return monitor_lobs_trace_start();
        } else if (*(const uint8_t *)data == 0U) {
            monitor_lobs_trace_stop();
        } else {
            return RESULT_PAYLOAD_ERR;
        }
        break;
    case MONITOR_LOBS_CH_TRACE_BLK:
        if ((type != TYPE_UINT16) || (data_len != sizeof(uint16_t))) {
            return RESULT_DATA_TYPE_ERR;
        }
        if (*(const uint16_t *)data >= MONITOR_LOBS_TRACE_MAX_BLOCKS) {
            return RESULT_PAYLOAD_ERR;
        }
        s_trace.block_index = *(const uint16_t *)data;
        s_trace.read_seq = 0U;
        break;
    case MONITOR_LOBS_CH_SCROLL_CTRL:
        if ((type != TYPE_UINT8) || (data_len != sizeof(uint8_t))) {
            return RESULT_DATA_TYPE_ERR;
        }
        if (*(const uint8_t *)data == 1U) {
            return monitor_lobs_scroll_start();
        } else if (*(const uint8_t *)data == 0U) {
            monitor_lobs_scroll_stop();
        } else {
            return RESULT_PAYLOAD_ERR;
        }
        break;
    case MONITOR_LOBS_CH_SCROLL_WINDOW:
        if ((type != TYPE_UINT16) || (data_len != sizeof(uint16_t))) {
            return RESULT_DATA_TYPE_ERR;
        }
        if ((*(const uint16_t *)data < 16U) || (*(const uint16_t *)data > MONITOR_LOBS_TRACE_CNT_MAX)) {
            return RESULT_PAYLOAD_ERR;
        }
        s_scroll.window_len = *(const uint16_t *)data;
        break;
    case MONITOR_LOBS_CH_SCROLL_BLK:
        if ((type != TYPE_UINT16) || (data_len != sizeof(uint16_t))) {
            return RESULT_DATA_TYPE_ERR;
        }
        /* Any write snaps a new frame: lock current FINALADDR as window end. */
        monitor_lobs_scroll_snapshot();
        s_scroll.block_index = *(const uint16_t *)data;
        break;
    case MONITOR_LOBS_CH_SMP_MODE:
        if ((type != TYPE_UINT8) || (data_len != sizeof(uint8_t))) {
            return RESULT_DATA_TYPE_ERR;
        }
        s_trace.cfg.two_group_en = (*(const uint8_t *)data != 0U);
        break;
    case MONITOR_LOBS_CH_SMP_GRP1:
        if ((type != TYPE_UINT8) || (data_len != sizeof(uint8_t))) {
            return RESULT_DATA_TYPE_ERR;
        }
        if (*(const uint8_t *)data >= MONITOR_LOBS_GROUP_AVAIL_MAX) {
            return RESULT_PAYLOAD_ERR;
        }
        s_trace.cfg.smp_grp1 = *(const uint8_t *)data;
        break;
    case MONITOR_LOBS_CH_SMP_GRP2:
        if ((type != TYPE_UINT8) || (data_len != sizeof(uint8_t))) {
            return RESULT_DATA_TYPE_ERR;
        }
        if (*(const uint8_t *)data >= MONITOR_LOBS_GROUP_AVAIL_MAX) {
            return RESULT_PAYLOAD_ERR;
        }
        s_trace.cfg.smp_grp2 = *(const uint8_t *)data;
        break;
    case MONITOR_LOBS_CH_SMP_BIT1_0:
    case MONITOR_LOBS_CH_SMP_BIT1_1:
    case MONITOR_LOBS_CH_SMP_BIT1_2:
    case MONITOR_LOBS_CH_SMP_BIT1_3:
    case MONITOR_LOBS_CH_SMP_BIT2_0:
    case MONITOR_LOBS_CH_SMP_BIT2_1:
    case MONITOR_LOBS_CH_SMP_BIT2_2:
    case MONITOR_LOBS_CH_SMP_BIT2_3:
    {
        uint8_t idx;

        if ((type != TYPE_UINT8) || (data_len != sizeof(uint8_t))) {
            return RESULT_DATA_TYPE_ERR;
        }
        if (*(const uint8_t *)data >= 96U) {
            return RESULT_PAYLOAD_ERR;
        }
        idx = (uint8_t)(channel - MONITOR_LOBS_CH_SMP_BIT1_0);
        if (idx < 4U) {
            s_trace.cfg.smp_bit1[idx] = *(const uint8_t *)data;
        } else {
            s_trace.cfg.smp_bit2[idx - 4U] = *(const uint8_t *)data;
        }
        break;
    }
    default:
        /* DI/DO/OE/TRACE_STAT/TRACE_DATA are read-only. */
        return RESULT_SET_ERR;
    }
    return RESULT_SUCCESS;
}

/*==============================================================================
 * Automatic registration (no app code involved)
 *============================================================================*/
static const uint16_t s_lobs_handler_channels[] = {
    MONITOR_LOBS_CH_GROUP,
    MONITOR_LOBS_CH_DI,
    MONITOR_LOBS_CH_DO,
    MONITOR_LOBS_CH_OE,
    MONITOR_LOBS_CH_TRIG_GROUP,
    MONITOR_LOBS_CH_TRIG_PIN,
    MONITOR_LOBS_CH_TRIG_SIGNAL,
    MONITOR_LOBS_CH_TRIG_MODE,
    MONITOR_LOBS_CH_TRACE_LEN,
    MONITOR_LOBS_CH_PRETRIG_LEN,
    MONITOR_LOBS_CH_SAMPLE_RATE,
    MONITOR_LOBS_CH_TRACE_CTRL,
    MONITOR_LOBS_CH_TRACE_STAT,
    MONITOR_LOBS_CH_TRACE_BLK,
    MONITOR_LOBS_CH_TRACE_DATA,
    MONITOR_LOBS_CH_TRACE_FINAL_ADDR,
    MONITOR_LOBS_CH_TRACE_TRIG_ADDR1,
    MONITOR_LOBS_CH_TRACE_TRIG_ADDR2,
    MONITOR_LOBS_CH_TRACE_TRIG_ADDR3,
    MONITOR_LOBS_CH_TRACE_TRIG_ADDR4,
    MONITOR_LOBS_CH_SCROLL_CTRL,
    MONITOR_LOBS_CH_SCROLL_STAT,
    MONITOR_LOBS_CH_SCROLL_WINDOW,
    MONITOR_LOBS_CH_SCROLL_BLK,
    MONITOR_LOBS_CH_SCROLL_DATA,
    MONITOR_LOBS_CH_SCROLL_FINAL_ADDR,
    MONITOR_LOBS_CH_SMP_MODE,
    MONITOR_LOBS_CH_SMP_GRP1,
    MONITOR_LOBS_CH_SMP_GRP2,
    MONITOR_LOBS_CH_SMP_BIT1_0,
    MONITOR_LOBS_CH_SMP_BIT1_1,
    MONITOR_LOBS_CH_SMP_BIT1_2,
    MONITOR_LOBS_CH_SMP_BIT1_3,
    MONITOR_LOBS_CH_SMP_BIT2_0,
    MONITOR_LOBS_CH_SMP_BIT2_1,
    MONITOR_LOBS_CH_SMP_BIT2_2,
    MONITOR_LOBS_CH_SMP_BIT2_3,
};

__attribute__((constructor, used)) static void monitor_lobs_register_handlers(void)
{
    for (uint32_t i = 0; i < sizeof(s_lobs_handler_channels) / sizeof(s_lobs_handler_channels[0]); i++) {
        monitor_channel_register_handler(s_lobs_handler_channels[i],
                                         monitor_lobs_channel_get,
                                         monitor_lobs_channel_set);
    }
}
