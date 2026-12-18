/*
 * Copyright (c) 2025 HPMicro
 *
 * SPDX-License-Identifier: BSD-3-Clause
 *
 */
#ifndef ESC_SPEED_H
#define ESC_SPEED_H

#include "board.h"
#include "over_zero.h"
#include "config.h"

/**
 * @file    esc_speed.h
 * @brief   BLDC sensorless speed estimation loop (0.1 ms).
 *
 * This module implements a periodic 0.1 ms (10 kHz) speed loop that:
 *   - computes the raw rotor speed (RPM) from the zero-crossing sector tick
 *     stored in @ref over_zero_cfg_t::speed_tick,
 *   - feeds it through @ref over_zero_speed_filter to produce a smoothed,
 *     tracked speed value stored in the per-motor motor_speed[] array.
 *
 * The loop is clocked by a GPTMR reload interrupt.  Only the speed is
 * *tracked* here; the tracked value (@ref over_zero_spd_para_t::speedout) is
 * the feedback source for a future speed PI loop.
 */

/* -------------------------------------------------------------------
 *  0.1 ms speed-loop timer resource
 *
 *  GPTMR0 CH0 is used here; the DShot input-capture path already occupies
 *  GPTMR0 CH2/CH3 and GPTMR1 CH2/CH3.
 * ------------------------------------------------------------------- */
#define ESC_SPEED_GPTMR            HPM_GPTMR0
#define ESC_SPEED_GPTMR_CH         0
#define ESC_SPEED_GPTMR_IRQ        IRQn_GPTMR0
#define ESC_SPEED_GPTMR_CLK        clock_gptmr0

#define ESC_SPEED_LOOP_US          (100)       /**< Speed-loop period: 100 us (0.1 ms) */
#define ESC_SPEED_LOOP_HZ          (10000)     /**< Speed-loop rate: 10 kHz */
#define ESC_SPEED_LOOP_S           (0.0001f)   /**< Speed-loop period in seconds */

/* GPTMR tick rate used for the reload count (1 us per tick). */
#define ESC_SPEED_GPTMR_TICK_HZ    (1000000UL)

/* -------------------------------------------------------------------
 *  Speed tracking filter parameters (per motor)
 * ------------------------------------------------------------------- */
#define ESC_SPEED_FILTER_COEF      (0.1f)      /**< Speed-error low-pass coefficient (EMA) */
#define ESC_SPEED_KP               (0.3f)      /**< PLL proportional gain */
#define ESC_SPEED_KI               (0.02f)     /**< PLL integral gain */
#define ESC_SPEED_RPM_MAX          (30000.0f)  /**< Speed clamp (RPM) */

/**
 * @brief Initialize one motor's speed-tracking parameter structure.
 *
 * @param[out] par  Pointer to @ref over_zero_spd_para_t to fill.
 */
#define ESC_SPEED_PARA_INIT(par)                                    \
    do {                                                            \
        (par)->speed        = 0.0f;                                 \
        (par)->err          = 0.0f;                                 \
        (par)->err_last     = 0.0f;                                 \
        (par)->filter_coef  = ESC_SPEED_FILTER_COEF;                \
        (par)->speedout     = 0.0f;                                 \
        (par)->kp           = ESC_SPEED_KP;                         \
        (par)->ki           = ESC_SPEED_KI;                         \
        (par)->mem          = 0.0f;                                 \
        (par)->integral_max =  ESC_SPEED_RPM_MAX;                   \
        (par)->integral_min = -ESC_SPEED_RPM_MAX;                   \
        (par)->output_max   =  ESC_SPEED_RPM_MAX;                   \
        (par)->output_min   = -ESC_SPEED_RPM_MAX;                   \
        (par)->func_getspd  = NULL;                                 \
    } while (0)

/**
 * @brief Initialize speed-tracking parameters for all four motors at once.
 *
 * @param[out] par_array  over_zero_spd_para_t array with at least 4 elements.
 */
#define ESC_SPEED_PARA_INIT_ALL(par_array)          \
    do {                                            \
        ESC_SPEED_PARA_INIT(&(par_array)[0]);       \
        ESC_SPEED_PARA_INIT(&(par_array)[1]);       \
        ESC_SPEED_PARA_INIT(&(par_array)[2]);       \
        ESC_SPEED_PARA_INIT(&(par_array)[3]);       \
    } while (0)

/**
 * @brief Initialize the speed module: init motor_speed[] and start the
 *        0.1 ms GPTMR reload interrupt.
 */
void esc_speed_init(void);

/**
 * @brief Compute raw rotor speed (RPM) from the zero-crossing sector tick.
 *
 * RPM = 60 / (pole_pairs * 6 * loop_time * ticks_per_sector).
 *
 * @param[in] cfg  Zero-crossing config (provides pole_num / loop_time_in_sec / speed_tick).
 * @return Raw rotor speed in RPM (0 when no sector tick is available yet).
 */
float esc_speed_cal_speed(volatile over_zero_cfg_t *cfg);

/**
 * @brief 0.1 ms speed loop body: compute raw speed for every motor and run the
 *        tracking filter (@ref over_zero_speed_filter) on motor_speed[].
 */
void esc_speed_loop(void);

#endif /* ESC_SPEED_H */
