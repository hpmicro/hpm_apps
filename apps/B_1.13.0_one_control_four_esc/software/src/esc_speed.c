/*
 * Copyright (c) 2025 HPMicro
 *
 * SPDX-License-Identifier: BSD-3-Clause
 *
 */
#include "esc_speed.h"
#include "hpm_gptmrv2_drv.h"

extern ATTR_PLACE_AT_FAST_RAM_WITH_ALIGNMENT(4) volatile over_zero_cfg_t motor_cfg[4];
extern ATTR_PLACE_AT_FAST_RAM_WITH_ALIGNMENT(4) volatile over_zero_spd_para_t motor_speed[4];

/**
 * @brief Compute raw rotor speed (RPM) from the zero-crossing sector tick.
 *
 * speed_tick counts PWM cycles in one 60-degree electrical sector
 * (1/6 electrical revolution).  For a motor with `pole_num` pole pairs:
 *
 *   t_sector = loop_time_in_sec * speed_tick
 *   t_mech   = pole_num * 6 * t_sector            (one mechanical rev)
 *   RPM      = 60 / t_mech
 *
 * Returns 0 while no zero-crossing has been locked yet (speed_tick == 0),
 * which lets the tracking filter simply hold its last value.
 */
float esc_speed_cal_speed(volatile over_zero_cfg_t *cfg)
{
    if (cfg->speed_tick == 0) {
        return 0.0f;
    }
    return 60.0f / (cfg->pole_num * 6.0f * cfg->loop_time_in_sec * (float)cfg->speed_tick);
}

/**
 * @brief 0.1 ms speed loop body.
 *
 * Called from the GPTMR reload ISR.  For each motor: compute the raw speed,
 * then run the low-pass + PI tracking filter.  The tracked value ends up in
 * motor_speed[].speedout and is the feedback for a future speed PI loop.
 */
void esc_speed_loop(void)
{
    for (uint8_t ch = 0; ch < 1; ch++) {
        motor_speed[ch].speed = esc_speed_cal_speed(&motor_cfg[ch]);

        /* over_zero_speed_filter() takes a non-volatile handle; motor_speed[]
         * is only written from this speed-loop ISR, so the cast is safe. */
        motor_speed[ch].speedout = over_zero_speed_filter((over_zero_spd_para_t *)&motor_speed[ch]);
    }
}

/* 0.1 ms GPTMR reload interrupt -> speed loop */
SDK_DECLARE_EXT_ISR_M(ESC_SPEED_GPTMR_IRQ, isr_esc_speed)
void isr_esc_speed(void)
{
    if (gptmr_check_status(ESC_SPEED_GPTMR, GPTMR_CH_RLD_STAT_MASK(ESC_SPEED_GPTMR_CH))) {
        gptmr_clear_status(ESC_SPEED_GPTMR, GPTMR_CH_RLD_STAT_MASK(ESC_SPEED_GPTMR_CH));
        esc_speed_loop();
    }
}

/**
 * @brief Initialize the speed module.
 *
 *  1. Reset motor_speed[] tracking parameters.
 *  2. Clock GPTMR0 and configure channel 0 as a free-running timer that
 *     reloads every 0.1 ms, then enable its reload interrupt.
 */
void esc_speed_init(void)
{
    //uint32_t gptmr_freq;
    //gptmr_channel_config_t config;

    ESC_SPEED_PARA_INIT_ALL(motor_speed);

    // /* GPTMR0 clock is configured in board_init_clock(); make sure it is
    //  * routed to core0 and read back the actual frequency. */
    // clock_add_to_group(ESC_SPEED_GPTMR_CLK, 0);
    // gptmr_freq = clock_get_frequency(ESC_SPEED_GPTMR_CLK);

    // gptmr_channel_get_default_config(ESC_SPEED_GPTMR, &config);
    // /* 1 us per timer tick */
    // config.prescaler = (uint16_t)(gptmr_freq / ESC_SPEED_GPTMR_TICK_HZ);
    // /* 100 ticks * 1 us = 0.1 ms */
    // config.reload    = ESC_SPEED_LOOP_US;
    // gptmr_channel_config(ESC_SPEED_GPTMR, ESC_SPEED_GPTMR_CH, &config, false);
    // gptmr_start_counter(ESC_SPEED_GPTMR, ESC_SPEED_GPTMR_CH);

    // gptmr_enable_irq(ESC_SPEED_GPTMR, GPTMR_CH_RLD_IRQ_MASK(ESC_SPEED_GPTMR_CH));
    // intc_m_enable_irq_with_priority(ESC_SPEED_GPTMR_IRQ, 5);
}
