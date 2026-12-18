/*
 * Copyright (c) 2025 HPMicro
 *
 * SPDX-License-Identifier: BSD-3-Clause
 *
 */

#include "hpm_timer.h"
#include "hpm_soc.h"
#include "hpm_clock_drv.h"
#include "hpm_mchtmr_drv.h"

#ifndef HPM_TIMER_MCHTMR_FREQ
#define HPM_TIMER_MCHTMR_FREQ 24000000u
#endif

static uint64_t s_ticks_offset;
static uint32_t s_mchtmr_freq = HPM_TIMER_MCHTMR_FREQ;

static inline uint64_t hpm_timer_get_ticks(void)
{
    volatile uint32_t *mtime = (volatile uint32_t *)(uintptr_t)&HPM_MCHTMR->MTIME;
    uint32_t hi0;
    uint32_t lo;
    uint32_t hi1;

    do {
        hi0 = mtime[1];
        lo  = mtime[0];
        hi1 = mtime[1];
    } while (hi0 != hi1);

    return ((uint64_t)hi1 << 32) | lo;
}

void hpm_timer_init(void)
{
    uint32_t freq = clock_get_frequency(clock_mchtmr0);
    if (freq != 0u) {
        s_mchtmr_freq = freq;
    } else {
        s_mchtmr_freq = HPM_TIMER_MCHTMR_FREQ;
    }

    hpm_timer_clear();
}

void hpm_timer_clear(void)
{
    s_ticks_offset = hpm_timer_get_ticks();
}

uint32_t hpm_timer_get_ms(void)
{
    uint64_t ticks = hpm_timer_get_ticks() - s_ticks_offset;
    return (uint32_t)(ticks / (s_mchtmr_freq / 1000u));
}

uint32_t hpm_timer_get_us(void)
{
    uint64_t ticks = hpm_timer_get_ticks() - s_ticks_offset;
    return (uint32_t)(ticks / (s_mchtmr_freq / 1000000u));
}

void hpm_timer_delay_ms(uint32_t ms)
{
    uint64_t start = hpm_timer_get_ticks();
    uint64_t ticks = ((uint64_t)ms * s_mchtmr_freq) / 1000u;

    while ((hpm_timer_get_ticks() - start) < ticks) {
    }
}

void hpm_timer_delay_us(uint32_t us)
{
    uint64_t start = hpm_timer_get_ticks();
    uint64_t ticks = ((uint64_t)us * s_mchtmr_freq) / 1000000u;

    while ((hpm_timer_get_ticks() - start) < ticks) {
    }
}
